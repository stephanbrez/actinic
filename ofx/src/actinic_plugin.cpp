// Actinic Develop Spike — OFX filter wrapper.
//
// Rules (contracts VAL-HOST-*, VAL-IMPORT-*, VAL-ANALYZE-*, VAL-RENDER-*):
//   - Import/Analyze run only from changedParam with reason UserEdited and
//     write inside one beginEditBlock/endEditBlock;
//   - render reads params but never writes any; no mutable shared state;
//   - no overlay interact, no isIdentity override, tiles declared off;
//   - Analyze fetchImage uses the source clip's RoD as explicit region;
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
#include "log.hpp"
#include "render_core.hpp"
#include "sha256.hpp"
#include "stats.hpp"
#include "transform.hpp"

#include "ofxsImageEffect.h"
#include "ofxsParam.h"

#ifndef ACTINIC_PLUGIN_ID
#define ACTINIC_PLUGIN_ID "org.actinic.DevelopSpike"
#endif

namespace {

const std::string kPluginId = ACTINIC_PLUGIN_ID;
const std::string kPluginLabel = "Actinic Develop Spike";
const std::string kPluginGrouping = "Actinic";

const char *kBuildId = "buildId";
const char *kCalibPath = "calibrationPath";
const char *kImportBtn = "importCalibration";
const char *kAnalyzeBtn = "analyzeSource";
const char *kGain[3] = {"gainR", "gainG", "gainB"};
const char *kOffset[3] = {"offsetR", "offsetG", "offsetB"};
const char *kProvPath = "provSourcePath";
const char *kProvSchema = "provSchemaVersion";
const char *kProvTime = "provImportTime";
const char *kProvSha = "provContentSha256";
const char *kStatMin[3] = {"statMinR", "statMinG", "statMinB"};
const char *kStatMax[3] = {"statMaxR", "statMaxG", "statMaxB"};
const char *kStatMean[3] = {"statMeanR", "statMeanG", "statMeanB"};
const char *kStatPixels = "statPixelCount";
const char *kStatNonFinite = "statNonFiniteCount";
const char *kAnalysisMeta = "analysisMeta";
const char *kAnalysisStatus = "analysisStatus";
const char *kStatus = "status";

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

void logAction(const std::string &instanceId, const std::string &action, const std::string &status,
               const std::string &extra = "") {
  std::string payload = "\"instance\":\"" + actinic::log::jsonEscape(instanceId) +
                        "\",\"action\":\"" + actinic::log::jsonEscape(action) +
                        "\",\"status\":\"" + actinic::log::jsonEscape(status) + "\"";
  if (!extra.empty()) payload += "," + extra;
  actinic::log::event(payload);
}

std::atomic<int> gInstanceCounter{0};

class ActinicPlugin : public OFX::ImageEffect {
public:
  explicit ActinicPlugin(OfxImageEffectHandle handle) : ImageEffect(handle) {
    srcClip_ = fetchClip("Source");
    dstClip_ = fetchClip("Output");
    pathParam_ = fetchStringParam(kCalibPath);
    provParams_[0] = fetchStringParam(kProvPath);
    provParams_[1] = fetchStringParam(kProvSchema);
    provParams_[2] = fetchStringParam(kProvTime);
    provParams_[3] = fetchStringParam(kProvSha);
    for (int c = 0; c < 3; ++c) {
      gainParams_[c] = fetchDoubleParam(kGain[c]);
      offsetParams_[c] = fetchDoubleParam(kOffset[c]);
      minParams_[c] = fetchDoubleParam(kStatMin[c]);
      maxParams_[c] = fetchDoubleParam(kStatMax[c]);
      meanParams_[c] = fetchDoubleParam(kStatMean[c]);
    }
    pixelsParam_ = fetchIntParam(kStatPixels);
    nonFiniteParam_ = fetchIntParam(kStatNonFinite);
    metaParam_ = fetchStringParam(kAnalysisMeta);
    analysisStatusParam_ = fetchStringParam(kAnalysisStatus);
    statusParam_ = fetchStringParam(kStatus);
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
      if (paramName == kImportBtn) doImport(args);
      else if (paramName == kAnalyzeBtn) doAnalyze(args);
      else logAction(instanceId_, "changedParam " + paramName, "ignored");
    } catch (const std::exception &e) {
      // Our own paths never let an exception cross the C boundary; report via
      // status param + message and log.
      std::string msg = std::string("Actinic internal error: ") + e.what();
      statusParam_->setValue(msg);
      sendMessage(OFX::Message::eMessageError, "actinic.internal", msg);
      logAction(instanceId_, paramName, "error",
                std::string("\"detail\":\"") + actinic::log::jsonEscape(e.what()) + "\"");
    }
  }

  void render(const OFX::RenderArguments &args) override {
    // Support's action wrapper catches everything; we rethrow only typed
    // suite exceptions (e.g. unsupported pixel format) and log every render.
    try {
      doRender(args);
    } catch (const OFX::Exception::Suite &e) {
      logAction(instanceId_, "render", "error",
                std::string("\"detail\":\"") + actinic::log::jsonEscape(e.what()) + "\"");
      throw;
    } catch (const std::exception &e) {
      logAction(instanceId_, "render", "error",
                std::string("\"detail\":\"") + actinic::log::jsonEscape(e.what()) + "\"");
      throw;
    }
  }

private:
  void doImport(const OFX::InstanceChangedArgs &args) {
    std::string path;
    pathParam_->getValue(path);
    logAction(instanceId_, "import", "start",
              std::string("\"path\":\"") + actinic::log::jsonEscape(path) + "\",\"time\":" +
                  std::to_string(args.time));
    actinic::LoadedCalibration loaded;
    try {
      loaded = actinic::loadCalibrationFileDetailed(path);
    } catch (const actinic::CalibrationError &e) {
      // Snapshot and provenance untouched; report via message + status param.
      std::string msg = std::string("Import failed: ") + e.what();
      beginEditBlock("actinic-import-status");
      statusParam_->setValue(msg);
      endEditBlock();
      sendMessage(OFX::Message::eMessageError, "actinic.import", msg);
      logAction(instanceId_, "import", "rejected",
                std::string("\"path\":\"") + actinic::log::jsonEscape(path) + "\",\"detail\":\"" +
                    actinic::log::jsonEscape(e.what()) + "\"");
      return;
    }

    beginEditBlock("actinic-import");
    for (int c = 0; c < 3; ++c) {
      gainParams_[c]->setValue(loaded.cal.gain[c]);
      offsetParams_[c]->setValue(loaded.cal.offset[c]);
    }
    provParams_[0]->setValue(path);
    provParams_[1]->setValue(std::to_string(actinic::kSupportedSchemaVersion));
    provParams_[2]->setValue(nowIso());
    provParams_[3]->setValue(actinic::sha256Hex(loaded.content));
    std::string ok = "Import ok: schema_version " + std::to_string(actinic::kSupportedSchemaVersion) +
                     " from " + path;
    statusParam_->setValue(ok);
    endEditBlock();
    std::string sha;
    provParams_[3]->getValue(sha);
    sendMessage(OFX::Message::eMessageMessage, "actinic.import", ok);
    logAction(instanceId_, "import", "ok",
              std::string("\"path\":\"") + actinic::log::jsonEscape(path) +
                  "\",\"sha256\":\"" + actinic::log::jsonEscape(sha) + "\"");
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
      // Record the failure honestly; never fabricate stats. Arm a read-only
      // probe of the source image metadata during the next render.
      probeNextRender_.store(true, std::memory_order_relaxed);
      std::string msg = "Analyze failed: fetchImage returned null at time " +
                        std::to_string(args.time) +
                        (rodOk ? " rod=" + rectDText(rod) : " (RoD unavailable)");
      beginEditBlock("actinic-analyze");
      analysisStatusParam_->setValue(msg);
      endEditBlock();
      sendMessage(OFX::Message::eMessageError, "actinic.analyze", msg);
      logAction(instanceId_, "analyze", "fetch-null",
                std::string("\"detail\":\"") + actinic::log::jsonEscape(msg) + "\"");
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
      logAction(instanceId_, "analyze", "unsupported-format", "\"meta\":\"" + actinic::log::jsonEscape(meta) + "\"");
      return;
    }

    actinic::ImageStats s = actinic::imageStats(
        static_cast<const float *>(img->getPixelData()), img->getRowBytes(), bounds.x1, bounds.y1,
        bounds.x2, bounds.y2);

    std::string warn;
    if (scale.x != 1.0 || scale.y != 1.0) warn += " WARNING: renderScale != 1";
    if (rodOk &&
        (static_cast<double>(bounds.x2 - bounds.x1) < (rod.x2 - rod.x1) * scale.x - 0.5 ||
         static_cast<double>(bounds.y2 - bounds.y1) < (rod.y2 - rod.y1) * scale.y - 0.5)) {
      warn += " WARNING: fetched bounds smaller than source RoD at current scale";
      probeNextRender_.store(true, std::memory_order_relaxed);
    }
    std::string msg = "Analyze ok: " + std::to_string(s.pixelCount) + " pixels" + warn;

    beginEditBlock("actinic-analyze");
    for (int c = 0; c < 3; ++c) {
      minParams_[c]->setValue(s.ch[c].min);
      maxParams_[c]->setValue(s.ch[c].max);
      meanParams_[c]->setValue(s.ch[c].mean);
    }
    pixelsParam_->setValue(static_cast<int>(s.pixelCount));
    nonFiniteParam_->setValue(static_cast<int>(s.nonFiniteCount));
    metaParam_->setValue(meta);
    analysisStatusParam_->setValue(msg);
    endEditBlock();
    sendMessage(warn.empty() ? OFX::Message::eMessageMessage : OFX::Message::eMessageWarning,
                "actinic.analyze", msg);
    logAction(instanceId_, "analyze", "ok",
              "\"meta\":\"" + actinic::log::jsonEscape(meta) + "\",\"pixels\":" +
                  std::to_string(s.pixelCount) + ",\"nonFinite\":" +
                  std::to_string(s.nonFiniteCount));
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

    // Render reads params, never writes them (VAL-ANALYZE-003).
    actinic::GainOffset g;
    for (int c = 0; c < 3; ++c) {
      double gv = 0.0, ov = 0.0;
      gainParams_[c]->getValue(gv);
      offsetParams_[c]->getValue(ov);
      g.gain[c] = gv;
      g.offset[c] = ov;
    }

    const OfxRectI sb = srcImg->getBounds();
    const OfxRectI db = dstImg->getBounds();
    OfxRectI win = args.renderWindow; // host window; clipped defensively only
    win.x1 = std::max(win.x1, std::max(sb.x1, db.x1));
    win.y1 = std::max(win.y1, std::max(sb.y1, db.y1));
    win.x2 = std::min(win.x2, std::min(sb.x2, db.x2));
    win.y2 = std::min(win.y2, std::min(sb.y2, db.y2));

    actinic::PixelWindow pw{win.x1, win.y1, win.x2, win.y2};
    actinic::renderWindow(static_cast<const float *>(srcImg->getPixelData()), srcImg->getRowBytes(),
                          static_cast<float *>(dstImg->getPixelData()), dstImg->getRowBytes(), pw, g);

    if (probeNextRender_.exchange(false, std::memory_order_relaxed)) {
      // Read-only probe (no param writes) so findings can state which render
      // contexts deliver full source image data.
      logAction(instanceId_, "render probe", "ok",
                "\"meta\":\"srcBounds=" + rectText(sb) + " scale=" + pointText(srcImg->getRenderScale()) +
                    " depth=" + OFX::mapBitDepthEnumToStr(srcImg->getPixelDepth()) + " components=" +
                    OFX::mapPixelComponentEnumToStr(srcImg->getPixelComponents()) + "\"");
    }

    logAction(instanceId_, "render", "ok",
              "\"window\":" + rectText(args.renderWindow) + ",\"clippedWindow\":" + rectText(win) +
                  ",\"dstBounds\":" + rectText(db) + ",\"srcBounds\":" + rectText(sb) +
                  ",\"scale\":" + pointText(args.renderScale) + ",\"time\":" +
                  std::to_string(args.time));
  }

  std::string instanceId_;
  OFX::Clip *srcClip_ = nullptr;
  OFX::Clip *dstClip_ = nullptr;
  OFX::StringParam *pathParam_ = nullptr;
  OFX::StringParam *provParams_[4] = {};
  OFX::DoubleParam *gainParams_[3] = {};
  OFX::DoubleParam *offsetParams_[3] = {};
  OFX::DoubleParam *minParams_[3] = {};
  OFX::DoubleParam *maxParams_[3] = {};
  OFX::DoubleParam *meanParams_[3] = {};
  OFX::IntParam *pixelsParam_ = nullptr;
  OFX::IntParam *nonFiniteParam_ = nullptr;
  OFX::StringParam *metaParam_ = nullptr;
  OFX::StringParam *analysisStatusParam_ = nullptr;
  OFX::StringParam *statusParam_ = nullptr;
  std::atomic<bool> probeNextRender_{false};
};

class ActinicPluginFactory : public OFX::PluginFactoryHelper<ActinicPluginFactory> {
public:
  ActinicPluginFactory() : PluginFactoryHelper(kPluginId, 1, 0) {}

  void load() override { logAction("global", "load", "ok"); }

  void describe(OFX::ImageEffectDescriptor &desc) override {
    desc.setLabels(kPluginLabel, kPluginLabel, kPluginLabel);
    desc.setPluginGrouping(kPluginGrouping);
    desc.setPluginDescription(
        "Phase 1 feasibility spike: JSON calibration import, persistent numeric snapshot, "
        "per-channel gain/offset transform, full-image analysis. CPU only, float RGBA.");
    // Resolve's effect list also consults the General context; declare both.
    desc.addSupportedContext(OFX::eContextFilter);
    desc.addSupportedContext(OFX::eContextGeneral);
    desc.addSupportedBitDepth(OFX::eBitDepthFloat);
    desc.setSupportsTiles(false);        // VAL-RENDER-001
    desc.setHostFrameThreading(false);
    desc.setRenderThreadSafety(OFX::eRenderFullySafe); // VAL-RENDER-003
    desc.setSupportsMultiResolution(true);
    desc.setTemporalClipAccess(false);
    desc.setRenderTwiceAlways(false);
    desc.setSingleInstance(false);
    desc.setSupportsMultipleClipDepths(false);
    // No overlay interact is declared (VAL-HOST-003).
    logAction("global", "describe", "ok", "\"plugin\":\"" + kPluginId + "\"");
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
                    "\",\"detail\":\"" + actinic::log::jsonEscape(e.what()) + "\"");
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

    auto *buildId = desc.defineStringParam(kBuildId);
    buildId->setLabel("Build ID");
    buildId->setStringType(OFX::eStringTypeSingleLine);
    buildId->setDefault(ACTINIC_BUILD_ID);
    buildId->setEnabled(false);
    buildId->setAnimates(false);

    auto *path = desc.defineStringParam(kCalibPath);
    path->setLabel("Calibration JSON");
    path->setStringType(OFX::eStringTypeFilePath);
    path->setEvaluateOnChange(false); // path change alone must not re-render
    path->setAnimates(false);

    auto *importBtn = desc.definePushButtonParam(kImportBtn);
    importBtn->setLabel("Import");
    auto *analyzeBtn = desc.definePushButtonParam(kAnalyzeBtn);
    analyzeBtn->setLabel("Analyze");

    for (int c = 0; c < 3; ++c) {
      auto *gp = desc.defineDoubleParam(kGain[c]);
      gp->setLabel(std::string("Gain ") + "RGB"[c]);
      gp->setDefault(1.0);
      gp->setAnimates(false);
      gp->setEnabled(false); // snapshot edited only via Import
      auto *op = desc.defineDoubleParam(kOffset[c]);
      op->setLabel(std::string("Offset ") + "RGB"[c]);
      op->setDefault(0.0);
      op->setAnimates(false);
      op->setEnabled(false);
    }

    auto *provPath = desc.defineStringParam(kProvPath);
    provPath->setLabel("Source path");
    provPath->setEnabled(false);
    provPath->setAnimates(false);
    auto *provSchema = desc.defineStringParam(kProvSchema);
    provSchema->setLabel("Schema version");
    provSchema->setEnabled(false);
    provSchema->setAnimates(false);
    auto *provTime = desc.defineStringParam(kProvTime);
    provTime->setLabel("Import time");
    provTime->setEnabled(false);
    provTime->setAnimates(false);
    auto *provSha = desc.defineStringParam(kProvSha);
    provSha->setLabel("Content sha256");
    provSha->setEnabled(false);
    provSha->setAnimates(false);

    for (int c = 0; c < 3; ++c) {
      auto *mn = desc.defineDoubleParam(kStatMin[c]);
      mn->setLabel(std::string("Min ") + "RGB"[c]);
      mn->setDefault(0.0);
      mn->setEnabled(false);
      mn->setAnimates(false);
      auto *mx = desc.defineDoubleParam(kStatMax[c]);
      mx->setLabel(std::string("Max ") + "RGB"[c]);
      mx->setDefault(0.0);
      mx->setEnabled(false);
      mx->setAnimates(false);
      auto *mean = desc.defineDoubleParam(kStatMean[c]);
      mean->setLabel(std::string("Mean ") + "RGB"[c]);
      mean->setDefault(0.0);
      mean->setEnabled(false);
      mean->setAnimates(false);
    }
    auto *pixels = desc.defineIntParam(kStatPixels);
    pixels->setLabel("Pixel count");
    pixels->setDefault(0);
    pixels->setEnabled(false);
    pixels->setAnimates(false);
    auto *nonFinite = desc.defineIntParam(kStatNonFinite);
    nonFinite->setLabel("Non-finite pixels");
    nonFinite->setDefault(0);
    nonFinite->setEnabled(false);
    nonFinite->setAnimates(false);

    auto *meta = desc.defineStringParam(kAnalysisMeta);
    meta->setLabel("Analysis metadata");
    meta->setEnabled(false);
    meta->setAnimates(false);
    auto *analysisStatus = desc.defineStringParam(kAnalysisStatus);
    analysisStatus->setLabel("Analysis status");
    analysisStatus->setEnabled(false);
    analysisStatus->setAnimates(false);
    auto *status = desc.defineStringParam(kStatus);
    status->setLabel("Status");
    status->setEnabled(false);
    status->setAnimates(false);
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
