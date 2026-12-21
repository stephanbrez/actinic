// Actinic Develop — OFX filter wrapper (Phase 2).
//
// Rules (contracts VAL-OFX-*, VAL-CAL-*):
//   - Import/Analyze run only from changedParam with reason UserEdited and
//     write inside one beginEditBlock/endEditBlock;
//   - render reads the calibration params once and never writes any param;
//     no file/network I/O; no mutable shared state;
//   - the uncalibrated state (mode Uncalibrated, or Fixed with all-zero floors
//     or non-finite bounds) is an exact pass-through;
//   - no overlay interact, no isIdentity override, tiles declared off;
//   - exceptions never cross the C boundary from our own code paths.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <memory>
#include <stdexcept>
#include <string>

#include "build_id.h"
#include "calibration.hpp"
#include "develop.hpp"
#include "develop_params.hpp"
#include "log.hpp"
#include "sha256.hpp"
#include "stats.hpp"

#include "ofxsImageEffect.h"
#include "ofxsParam.h"

#ifndef ACTINIC_PLUGIN_ID
#define ACTINIC_PLUGIN_ID "org.actinic.Develop"
#endif

namespace {

const std::string kPluginId = ACTINIC_PLUGIN_ID;
const std::string kPluginLabel = "Actinic Develop";
const std::string kPluginGrouping = "Actinic";

// OFX rects are {x1,y1,x2,y2} (min, max).
std::string rectText(const OfxRectI &r) {
  return "[" + std::to_string(r.x1) + "," + std::to_string(r.y1) + "," + std::to_string(r.x2) + "," +
         std::to_string(r.y2) + "]";
}

std::string rectDText(const OfxRectD &r) {
  char buf[128];
  std::snprintf(buf, sizeof(buf), "[%.3f,%.3f,%.3f,%.3f]", r.x1, r.y1, r.x2, r.y2);
  return buf;
}

std::string pointText(const OfxPointD &p) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "[%.4f,%.4f]", p.x, p.y);
  return buf;
}

std::string nowIso() {
  time_t t = time(nullptr);
  struct tm tmv {};
  gmtime_r(&t, &tmv);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmv);
  return buf;
}

std::string quote(const std::string &s) { return "\"" + actinic::log::jsonEscape(s) + "\""; }

void logAction(const std::string &instanceId, const std::string &action, const std::string &status,
               const std::string &extra = "") {
  std::string payload = "\"instance\":" + quote(instanceId) + ",\"action\":" + quote(action) +
                        ",\"status\":" + quote(status);
  if (!extra.empty()) payload += "," + extra;
  actinic::log::event(payload);
}

std::atomic<int> gInstanceCounter{0};

class ActinicPlugin : public OFX::ImageEffect {
public:
  explicit ActinicPlugin(OfxImageEffectHandle handle) : ImageEffect(handle) {
    srcClip_ = fetchClip("Source");
    dstClip_ = fetchClip("Output");
    pathParam_ = fetchStringParam(actinic::kParamCalibPath);
    modeParam_ = fetchChoiceParam(actinic::kParamCalibrationMode);
    processModeParam_ = fetchChoiceParam(actinic::kParamProcessMode);
    profileParam_ = fetchChoiceParam(actinic::kParamCrosstalkProfile);
    for (int c = 0; c < 3; ++c) {
      floorParams_[c] = fetchDoubleParam(actinic::kParamFloors[c]);
      ceilParams_[c] = fetchDoubleParam(actinic::kParamCeils[c]);
      dmaxParams_[c] = fetchDoubleParam(actinic::kParamManualDmax[c]);
      dminParams_[c] = fetchDoubleParam(actinic::kParamManualDmin[c]);
      wpTrimParams_[c] = fetchDoubleParam(actinic::kParamWpTrim[c]);
      bpTrimParams_[c] = fetchDoubleParam(actinic::kParamBpTrim[c]);
      clipParams_[c] = fetchDoubleParam(actinic::kParamDiagClip[c]);
    }
    dmaxEnableParam_ = fetchBooleanParam(actinic::kParamManualDmaxEnable);
    dminEnableParam_ = fetchBooleanParam(actinic::kParamManualDminEnable);
    wpOffsetParam_ = fetchDoubleParam(actinic::kParamWhitePointOffset);
    bpOffsetParam_ = fetchDoubleParam(actinic::kParamBlackPointOffset);
    strengthParam_ = fetchDoubleParam(actinic::kParamCrosstalkStrength);
    provParams_[0] = fetchStringParam(actinic::kParamProvSourcePath);
    provParams_[1] = fetchStringParam(actinic::kParamProvSchemaVersion);
    provParams_[2] = fetchStringParam(actinic::kParamProvImportTime);
    provParams_[3] = fetchStringParam(actinic::kParamProvContentSha256);
    provParams_[4] = fetchStringParam(actinic::kParamProvMeta);
    metricsParam_ = fetchStringParam(actinic::kParamCarriedMetrics);
    diagNonFiniteParam_ = fetchIntParam(actinic::kParamDiagNonFinite);
    diagLeZeroParam_ = fetchIntParam(actinic::kParamDiagLeZero);
    diagGtOneParam_ = fetchIntParam(actinic::kParamDiagGtOne);
    metaParam_ = fetchStringParam(actinic::kParamAnalysisMeta);
    analysisStatusParam_ = fetchStringParam(actinic::kParamAnalysisStatus);
    statusParam_ = fetchStringParam(actinic::kParamStatus);
    paramSchemaParam_ = fetchStringParam(actinic::kParamParamSchemaVersion);
    instanceId_ = "inst-" + std::to_string(++gInstanceCounter);
    logAction(instanceId_, "instance create", "ok");
  }

  void changedParam(const OFX::InstanceChangedArgs &args, const std::string &paramName) override {
    const char *reason = args.reason == OFX::eChangeUserEdit     ? "UserEdited"
                         : args.reason == OFX::eChangePluginEdit ? "PluginEdited"
                                                                 : "Time";
    if (args.reason != OFX::eChangeUserEdit) {
      logAction(instanceId_, "changedParam " + paramName, std::string("ignored reason=") + reason);
      return;
    }
    try {
      if (paramName == actinic::kParamImportBtn) doImport(args);
      else if (paramName == actinic::kParamAnalyzeBtn) doAnalyze(args);
      else if (isCalibrationParam(paramName)) updateStatus("changedParam " + paramName);
      else logAction(instanceId_, "changedParam " + paramName, "ignored");
    } catch (const std::exception &e) {
      // Our own paths never let an exception cross the C boundary; report via
      // status param + message and log.
      std::string msg = std::string("Actinic internal error: ") + e.what();
      statusParam_->setValue(msg);
      sendMessage(OFX::Message::eMessageError, "actinic.internal", msg);
      logAction(instanceId_, paramName, "error", "\"detail\":" + quote(e.what()));
    }
  }

  void render(const OFX::RenderArguments &args) override {
    // Support's action wrapper catches everything; log here and rethrow so
    // the host still sees the failure.
    try {
      doRender(args);
    } catch (const OFX::Exception::Suite &e) {
      logAction(instanceId_, "render", "error", "\"detail\":" + quote(e.what()));
      throw;
    } catch (const std::exception &e) {
      logAction(instanceId_, "render", "error", "\"detail\":" + quote(e.what()));
      throw;
    }
  }

private:
  static bool isCalibrationParam(const std::string &name) {
    if (name == actinic::kParamCalibrationMode || name == actinic::kParamProcessMode ||
        name == actinic::kParamManualDmaxEnable || name == actinic::kParamManualDminEnable ||
        name == actinic::kParamWhitePointOffset || name == actinic::kParamBlackPointOffset ||
        name == actinic::kParamCrosstalkProfile || name == actinic::kParamCrosstalkStrength)
      return true;
    for (int c = 0; c < 3; ++c)
      if (name == actinic::kParamFloors[c] || name == actinic::kParamCeils[c] ||
          name == actinic::kParamManualDmax[c] || name == actinic::kParamManualDmin[c] ||
          name == actinic::kParamWpTrim[c] || name == actinic::kParamBpTrim[c])
        return true;
    return false;
  }

  // Reads the calibration params once (VAL-OFX-003: one read per render call).
  actinic::DevelopParams readDevelopParams() {
    actinic::DevelopParams p;
    int mode = 0;
    modeParam_->getValue(mode);
    p.fixed = mode == 1; // 0 = Uncalibrated, 1 = Fixed
    int pm = 0;
    processModeParam_->getValue(pm);
    p.process_mode = pm == 1 ? actinic::ProcessMode::BW : actinic::ProcessMode::C41;
    for (int c = 0; c < 3; ++c) {
      floorParams_[c]->getValue(p.floors[c]);
      ceilParams_[c]->getValue(p.ceils[c]);
      dmaxParams_[c]->getValue(p.manual_dmax[c]);
      dminParams_[c]->getValue(p.manual_dmin[c]);
      wpTrimParams_[c]->getValue(p.white_point_trim[c]);
      bpTrimParams_[c]->getValue(p.black_point_trim[c]);
    }
    dmaxEnableParam_->getValue(p.manual_dmax_enable);
    dminEnableParam_->getValue(p.manual_dmin_enable);
    wpOffsetParam_->getValue(p.white_point_offset);
    bpOffsetParam_->getValue(p.black_point_offset);
    strengthParam_->getValue(p.crosstalk_strength);
    int profile = 0;
    profileParam_->getValue(profile);
    const std::vector<std::string> choices = actinic::crosstalkProfileChoices();
    p.crosstalk_profile = profile >= 0 && static_cast<size_t>(profile) < choices.size()
                              ? choices[static_cast<size_t>(profile)]
                              : std::string();
    return p;
  }

  void updateStatus(const std::string &action) {
    const actinic::DevelopParams p = readDevelopParams();
    const std::string status = actinic::developStatus(p);
    beginEditBlock("actinic-status");
    statusParam_->setValue(status);
    endEditBlock();
    logAction(instanceId_, action, "ok", "\"status\":" + quote(status));
  }

  void doImport(const OFX::InstanceChangedArgs &args) {
    std::string path;
    pathParam_->getValue(path);
    logAction(instanceId_, "import", "start",
              "\"path\":" + quote(path) + ",\"time\":" + std::to_string(args.time));
    actinic::LoadedCalibrationV2 loaded;
    try {
      loaded = actinic::loadCalibrationFileDetailedV2(path);
    } catch (const actinic::CalibrationError &e) {
      // Snapshot and provenance untouched; report via message + status param.
      std::string msg = std::string("Import failed: ") + e.what();
      beginEditBlock("actinic-import-status");
      statusParam_->setValue(msg);
      endEditBlock();
      sendMessage(OFX::Message::eMessageError, "actinic.import", msg);
      logAction(instanceId_, "import", "rejected",
                "\"path\":" + quote(path) + ",\"detail\":" + quote(e.what()));
      return;
    }

    const actinic::DevelopParamValues values = actinic::mapCalibrationToParams(
        loaded.cal, path, nowIso(), actinic::sha256Hex(loaded.content));
    const int profileIdx = actinic::crosstalkProfileIndex(values.dev.crosstalk_profile);
    if (profileIdx < 0) throw std::logic_error("imported crosstalk profile is not a choice option");

    // One edit block: the host undo treats the whole import as one step
    // (VAL-CAL-002).
    beginEditBlock("actinic-import");
    modeParam_->setValue(1); // calibration mode = Fixed
    processModeParam_->setValue(values.dev.process_mode == actinic::ProcessMode::BW ? 1 : 0);
    for (int c = 0; c < 3; ++c) {
      floorParams_[c]->setValue(values.dev.floors[c]);
      ceilParams_[c]->setValue(values.dev.ceils[c]);
      dmaxParams_[c]->setValue(values.dev.manual_dmax[c]);
      dminParams_[c]->setValue(values.dev.manual_dmin[c]);
      wpTrimParams_[c]->setValue(values.dev.white_point_trim[c]);
      bpTrimParams_[c]->setValue(values.dev.black_point_trim[c]);
    }
    dmaxEnableParam_->setValue(values.dev.manual_dmax_enable);
    dminEnableParam_->setValue(values.dev.manual_dmin_enable);
    wpOffsetParam_->setValue(values.dev.white_point_offset);
    bpOffsetParam_->setValue(values.dev.black_point_offset);
    profileParam_->setValue(profileIdx);
    strengthParam_->setValue(values.dev.crosstalk_strength);
    provParams_[0]->setValue(values.prov_source_path);
    provParams_[1]->setValue(values.prov_schema_version);
    provParams_[2]->setValue(values.prov_import_time);
    provParams_[3]->setValue(values.prov_content_sha256);
    provParams_[4]->setValue(values.prov_meta);
    metricsParam_->setValue(values.carried_metrics);
    statusParam_->setValue(actinic::developStatus(values.dev) + " (imported from " + path + ")");
    endEditBlock();
    std::string sha;
    provParams_[3]->getValue(sha);
    sendMessage(OFX::Message::eMessageMessage, "actinic.import",
                "Import ok: schema_version " + values.prov_schema_version + " from " + path);
    logAction(instanceId_, "import", "ok",
              "\"path\":" + quote(path) + ",\"sha256\":" + quote(sha));
  }

  void doAnalyze(const OFX::InstanceChangedArgs &args) {
    logAction(instanceId_, "analyze", "start", "\"time\":" + std::to_string(args.time));
    OfxRectD rod = {0.0, 0.0, 0.0, 0.0};
    bool rodOk = true;
    try {
      rod = srcClip_->getRegionOfDefinition(args.time);
    } catch (...) {
      rodOk = false;
    }
    std::unique_ptr<OFX::Image> img(srcClip_->fetchImage(args.time, rodOk ? &rod : nullptr));

    if (!img) {
      std::string msg = "Analyze failed: fetchImage returned null at time " +
                        std::to_string(args.time) +
                        (rodOk ? " rod=" + rectDText(rod) : " (RoD unavailable)");
      beginEditBlock("actinic-analyze");
      analysisStatusParam_->setValue(msg);
      endEditBlock();
      sendMessage(OFX::Message::eMessageError, "actinic.analyze", msg);
      logAction(instanceId_, "analyze", "fetch-null", "\"detail\":" + quote(msg));
      return;
    }

    const OfxRectI bounds = img->getBounds();
    const OfxRectI imgRod = img->getRegionOfDefinition();
    const OfxPointD scale = img->getRenderScale();
    OFX::BitDepthEnum depth = img->getPixelDepth();
    OFX::PixelComponentEnum comps = img->getPixelComponents();
    std::string meta = "bounds=" + rectText(bounds) + " imgRoD=" + rectText(imgRod) +
                       (rodOk ? " clipRoD=" + rectDText(rod) : " clipRoD=unavailable") +
                       " scale=" + pointText(scale) + " depth=" + OFX::mapBitDepthEnumToStr(depth) +
                       " components=" + OFX::mapPixelComponentEnumToStr(comps) +
                       " time=" + std::to_string(args.time);

    if (depth != OFX::eBitDepthFloat || comps != OFX::ePixelComponentRGBA) {
      std::string msg = std::string("Analyze failed: unsupported image format depth=") +
                        OFX::mapBitDepthEnumToStr(depth) + " components=" +
                        OFX::mapPixelComponentEnumToStr(comps);
      beginEditBlock("actinic-analyze");
      analysisStatusParam_->setValue(msg);
      metaParam_->setValue(meta);
      endEditBlock();
      sendMessage(OFX::Message::eMessageError, "actinic.analyze", msg);
      logAction(instanceId_, "analyze", "unsupported-format", "\"meta\":" + quote(meta));
      return;
    }

    // Diagnostics only: Analyze never writes a calibration param and does not
    // touch the rendered output (VAL-OFX-004).
    const actinic::RenderDiagnostics d = actinic::imageDiagnostics(
        static_cast<const float *>(img->getPixelData()), img->getRowBytes(), bounds.x1, bounds.y1,
        bounds.x2, bounds.y2);

    std::string warn;
    if (scale.x != 1.0 || scale.y != 1.0) warn += " WARNING: renderScale != 1";
    if (rodOk &&
        (static_cast<double>(bounds.x2 - bounds.x1) < (rod.x2 - rod.x1) * scale.x - 0.5 ||
         static_cast<double>(bounds.y2 - bounds.y1) < (rod.y2 - rod.y1) * scale.y - 0.5))
      warn += " WARNING: fetched bounds smaller than source RoD at current scale";
    warn += actinic::developSpanWarning(readDevelopParams());

    char clipBuf[96];
    std::snprintf(clipBuf, sizeof(clipBuf), "clip=(%.6g,%.6g,%.6g)", d.clipFraction[0],
                  d.clipFraction[1], d.clipFraction[2]);
    const long long pixels =
        static_cast<long long>(bounds.x2 - bounds.x1) * static_cast<long long>(bounds.y2 - bounds.y1);
    std::string msg = "Analyze ok: " + std::to_string(pixels) + " pixels" +
                      "; nonFinite=" + std::to_string(d.nonFinite) +
                      " leZero=" + std::to_string(d.leZero) + " gtOne=" + std::to_string(d.gtOne) +
                      "; " + clipBuf + warn;

    auto clampInt = [](long long v) {
      return static_cast<int>(std::min<long long>(v, 2147483647LL));
    };
    beginEditBlock("actinic-analyze");
    for (int c = 0; c < 3; ++c) clipParams_[c]->setValue(d.clipFraction[c]);
    diagNonFiniteParam_->setValue(clampInt(d.nonFinite));
    diagLeZeroParam_->setValue(clampInt(d.leZero));
    diagGtOneParam_->setValue(clampInt(d.gtOne));
    metaParam_->setValue(meta);
    analysisStatusParam_->setValue(msg);
    endEditBlock();
    sendMessage(warn.empty() ? OFX::Message::eMessageMessage : OFX::Message::eMessageWarning,
                "actinic.analyze", msg);
    logAction(instanceId_, "analyze", "ok",
              "\"meta\":" + quote(meta) + ",\"nonFinite\":" + std::to_string(d.nonFinite) +
                  ",\"leZero\":" + std::to_string(d.leZero) + ",\"gtOne\":" +
                  std::to_string(d.gtOne));
  }

  void doRender(const OFX::RenderArguments &args) {
    std::unique_ptr<OFX::Image> srcImg(srcClip_->fetchImage(args.time));
    std::unique_ptr<OFX::Image> dstImg(dstClip_->fetchImage(args.time));
    if (!srcImg || !dstImg) {
      logAction(instanceId_, "render", "error",
                std::string("\"detail\":\"fetchImage returned null (src=") +
                    (srcImg ? "ok" : "null") + ", dst=" + (dstImg ? "ok" : "null") + ")\"");
      throw OFX::Exception::Suite(kOfxStatFailed);
    }
    if (srcImg->getPixelDepth() != OFX::eBitDepthFloat ||
        srcImg->getPixelComponents() != OFX::ePixelComponentRGBA ||
        dstImg->getPixelDepth() != OFX::eBitDepthFloat ||
        dstImg->getPixelComponents() != OFX::ePixelComponentRGBA) {
      logAction(instanceId_, "render", "error",
                std::string("\"detail\":\"unsupported format depth=") +
                    OFX::mapBitDepthEnumToStr(srcImg->getPixelDepth()) + " components=" +
                    OFX::mapPixelComponentEnumToStr(srcImg->getPixelComponents()) + "\"");
      throw OFX::Exception::Suite(kOfxStatErrUnsupported);
    }

    // Read the param snapshot once (VAL-OFX-003): the render is a pure
    // per-pixel function of these values; no file access, no param writes.
    const actinic::DevelopParams p = readDevelopParams();
    std::string provSha, paramSchema;
    provParams_[3]->getValue(provSha);
    paramSchemaParam_->getValue(paramSchema);

    const OfxRectI sb = srcImg->getBounds();
    const OfxRectI db = dstImg->getBounds();
    OfxRectI win = args.renderWindow; // host window; clipped defensively only
    win.x1 = std::max(win.x1, std::max(sb.x1, db.x1));
    win.y1 = std::max(win.y1, std::max(sb.y1, db.y1));
    win.x2 = std::min(win.x2, std::min(sb.x2, db.x2));
    win.y2 = std::min(win.y2, std::min(sb.y2, db.y2));

    const actinic::PixelWindow pw{win.x1, win.y1, win.x2, win.y2};
    const actinic::PixelWindow hostWindow{args.renderWindow.x1, args.renderWindow.y1,
                                          args.renderWindow.x2, args.renderWindow.y2};
    const int st = actinic::renderDevelopWindow(
        static_cast<const float *>(srcImg->getPixelData()), srcImg->getRowBytes(),
        static_cast<float *>(dstImg->getPixelData()), dstImg->getRowBytes(), pw, p,
        args.renderScale.x);
    if (st != 0) {
      // FFI/core error: failed render + logged error, never garbage pixels.
      logAction(instanceId_, "render", "error",
                "\"detail\":\"develop render failed with negpy_ffi error " + std::to_string(st) +
                    "\",\"provSha256\":" +
                    quote(provSha.empty() ? "none" : provSha));
      throw OFX::Exception::Suite(kOfxStatFailed);
    }

    logAction(instanceId_, "render", "ok",
              actinic::developRenderLogPayload(p, paramSchema, provSha, hostWindow, pw,
                                               args.renderScale.x, args.renderScale.y));
  }

  std::string instanceId_;
  OFX::Clip *srcClip_ = nullptr;
  OFX::Clip *dstClip_ = nullptr;
  OFX::StringParam *pathParam_ = nullptr;
  OFX::ChoiceParam *modeParam_ = nullptr;
  OFX::ChoiceParam *processModeParam_ = nullptr;
  OFX::ChoiceParam *profileParam_ = nullptr;
  OFX::DoubleParam *floorParams_[3] = {};
  OFX::DoubleParam *ceilParams_[3] = {};
  OFX::DoubleParam *dmaxParams_[3] = {};
  OFX::DoubleParam *dminParams_[3] = {};
  OFX::DoubleParam *wpTrimParams_[3] = {};
  OFX::DoubleParam *bpTrimParams_[3] = {};
  OFX::DoubleParam *clipParams_[3] = {};
  OFX::BooleanParam *dmaxEnableParam_ = nullptr;
  OFX::BooleanParam *dminEnableParam_ = nullptr;
  OFX::DoubleParam *wpOffsetParam_ = nullptr;
  OFX::DoubleParam *bpOffsetParam_ = nullptr;
  OFX::DoubleParam *strengthParam_ = nullptr;
  OFX::StringParam *provParams_[5] = {};
  OFX::StringParam *metricsParam_ = nullptr;
  OFX::IntParam *diagNonFiniteParam_ = nullptr;
  OFX::IntParam *diagLeZeroParam_ = nullptr;
  OFX::IntParam *diagGtOneParam_ = nullptr;
  OFX::StringParam *metaParam_ = nullptr;
  OFX::StringParam *analysisStatusParam_ = nullptr;
  OFX::StringParam *statusParam_ = nullptr;
  OFX::StringParam *paramSchemaParam_ = nullptr;
};

class ActinicPluginFactory : public OFX::PluginFactoryHelper<ActinicPluginFactory> {
public:
  ActinicPluginFactory() : PluginFactoryHelper(kPluginId, 1, 0) {}

  void load() override { logAction("global", "load", "ok"); }

  void describe(OFX::ImageEffectDescriptor &desc) override {
    desc.setLabels(kPluginLabel, kPluginLabel, kPluginLabel);
    desc.setPluginGrouping(kPluginGrouping);
    desc.setPluginDescription(
        "Film negative development: imports a schema-v2 calibration JSON or takes hand-entered "
        "bounds, and renders NegPy's normalized log density (fixed calibration). CPU only, "
        "float RGBA.");
    // Resolve's effect list also consults the General context; declare both.
    desc.addSupportedContext(OFX::eContextFilter);
    desc.addSupportedContext(OFX::eContextGeneral);
    desc.addSupportedBitDepth(OFX::eBitDepthFloat);
    desc.setSupportsTiles(false);        // VAL-RENDER-001
    desc.setHostFrameThreading(false);
    // eRenderFullySafe: the render reads params and touches only the images the
    // host handed this instance; the core has no shared mutable state (the FFI
    // kernels are thread-safe and deterministic, negpy_ffi.h; the action log is
    // mutex-guarded and never throws).
    desc.setRenderThreadSafety(OFX::eRenderFullySafe);
    desc.setSupportsMultiResolution(true);
    desc.setTemporalClipAccess(false);
    desc.setRenderTwiceAlways(false);
    desc.setSingleInstance(false);
    desc.setSupportsMultipleClipDepths(false);
    // No overlay interact is declared (VAL-HOST-003).
    logAction("global", "describe", "ok", "\"plugin\":" + quote(kPluginId));
  }

  void describeInContext(OFX::ImageEffectDescriptor &desc, OFX::ContextEnum context) override {
    logAction("global", "describeInContext", "start",
              std::string("\"context\":\"") + OFX::mapContextEnumToStr(context) + "\"");
    try {
      describeInContextBody(desc, context);
      logAction("global", "describeInContext", "ok",
                std::string("\"context\":\"") + OFX::mapContextEnumToStr(context) + "\"");
    } catch (const std::exception &e) {
      logAction("global", "describeInContext", "error",
                std::string("\"context\":\"") + OFX::mapContextEnumToStr(context) +
                    "\",\"detail\":" + quote(e.what()));
      throw;
    }
  }

  void describeInContextBody(OFX::ImageEffectDescriptor &desc, OFX::ContextEnum context) {
    (void)context; // filter and general use the same single-input effect shape
    OFX::ClipDescriptor *src = desc.defineClip("Source");
    src->addSupportedComponent(OFX::ePixelComponentRGBA);
    src->setSupportsTiles(false);
    OFX::ClipDescriptor *dst = desc.defineClip("Output");
    dst->addSupportedComponent(OFX::ePixelComponentRGBA);
    dst->setSupportsTiles(false);

    auto *buildId = desc.defineStringParam(actinic::kParamBuildId);
    buildId->setLabel("Build ID");
    buildId->setStringType(OFX::eStringTypeSingleLine);
    buildId->setDefault(ACTINIC_BUILD_ID);
    buildId->setEnabled(false);
    buildId->setAnimates(false);

    auto *paramSchema = desc.defineStringParam(actinic::kParamParamSchemaVersion);
    paramSchema->setLabel("Param schema version");
    paramSchema->setStringType(OFX::eStringTypeSingleLine);
    paramSchema->setDefault(actinic::kParamSchemaVersionValue);
    paramSchema->setEnabled(false);
    paramSchema->setAnimates(false);

    auto *path = desc.defineStringParam(actinic::kParamCalibPath);
    path->setLabel("Calibration JSON");
    path->setStringType(OFX::eStringTypeFilePath);
    path->setEvaluateOnChange(false); // path change alone must not re-render
    path->setAnimates(false);

    auto *importBtn = desc.definePushButtonParam(actinic::kParamImportBtn);
    importBtn->setLabel("Import");
    auto *analyzeBtn = desc.definePushButtonParam(actinic::kParamAnalyzeBtn);
    analyzeBtn->setLabel("Analyze");

    // Every spec-table param: ids, labels, defaults, ranges and choice orders
    // are frozen (develop_params.hpp); E6/Transparency is a Phase 2 non-goal
    // and is not offered anywhere.
    for (const actinic::ParamSpec &spec : actinic::paramSpecs()) {
      switch (spec.kind) {
      case actinic::ParamKind::Choice: {
        auto *p = desc.defineChoiceParam(spec.id);
        p->setLabel(spec.label);
        for (const std::string &option : spec.options) p->appendOption(option);
        p->setDefault(spec.defIndex);
        p->setAnimates(false);
        break;
      }
      case actinic::ParamKind::Double: {
        auto *p = desc.defineDoubleParam(spec.id);
        p->setLabel(spec.label);
        p->setDefault(spec.defValue);
        if (spec.rangeMin != spec.rangeMax) p->setRange(spec.rangeMin, spec.rangeMax);
        if (spec.dispMin != spec.dispMax) p->setDisplayRange(spec.dispMin, spec.dispMax);
        p->setAnimates(false);
        break;
      }
      case actinic::ParamKind::Bool: {
        auto *p = desc.defineBooleanParam(spec.id);
        p->setLabel(spec.label);
        p->setDefault(false);
        p->setAnimates(false);
        break;
      }
      case actinic::ParamKind::StringRO: {
        auto *p = desc.defineStringParam(spec.id);
        p->setLabel(spec.label);
        p->setStringType(OFX::eStringTypeSingleLine);
        if (!spec.defString.empty()) p->setDefault(spec.defString);
        p->setEnabled(false);
        p->setAnimates(false);
        break;
      }
      case actinic::ParamKind::IntRO: {
        auto *p = desc.defineIntParam(spec.id);
        p->setLabel(spec.label);
        p->setDefault(0);
        p->setEnabled(false);
        p->setAnimates(false);
        break;
      }
      case actinic::ParamKind::DoubleRO: {
        auto *p = desc.defineDoubleParam(spec.id);
        p->setLabel(spec.label);
        p->setDefault(0.0);
        p->setEnabled(false);
        p->setAnimates(false);
        break;
      }
      }
    }
  }

  OFX::ImageEffect *createInstance(OfxImageEffectHandle handle, OFX::ContextEnum context) override {
    (void)context;
    return new ActinicPlugin(handle);
  }
};

} // namespace

namespace OFX {
namespace Plugin {
void getPluginIDs(OFX::PluginFactoryArray &ids) { ids.push_back(new ActinicPluginFactory()); }
}
} // namespace OFX
