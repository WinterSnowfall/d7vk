#include "ddraw_options.h"

namespace dxvk {

  D3DOptions::D3DOptions(const Config& config) {
    this->glideCompatibilityMode  = config.getOption<bool>("ddraw.glideCompatibilityMode",  false);
    this->forceMultiThreaded      = config.getOption<bool>("ddraw.forceMultiThreaded",      false);
    this->forceSWVP               = config.getOption<bool>("ddraw.forceSWVP",               false);
    this->forceLegacyModeFilter   = config.getOption<bool>("ddraw.forceLegacyModeFilter",   false);
    this->forceLegacyAspectRatio  = config.getOption<bool>("ddraw.forceLegacyAspectRatio",  false);
    this->alternateModeOrdering   = config.getOption<bool>("ddraw.alternateModeOrdering",   false);
    this->maskLowRefreshRateModes = config.getOption<bool>("ddraw.maskLowRefreshRateModes",  true);
    this->forceWindowResize       = config.getOption<bool>("ddraw.forceWindowResize",       false);
    this->managedVertexBuffers    = config.getOption<bool>("ddraw.managedVertexBuffers",    false);
    this->supportR3G3B2           = config.getOption<bool>("ddraw.supportR3G3B2",           false);
    this->supportD16              = config.getOption<bool>("ddraw.supportD16",               true);
    this->support32BitDepth       = config.getOption<bool>("ddraw.support32BitDepth",        true);
    this->useD24X8forD32          = config.getOption<bool>("ddraw.useD24X8forD32",          false);
    this->useD16forD24X8          = config.getOption<bool>("ddraw.useD16forD24X8",          false);
    this->report8BitMode          = config.getOption<bool>("ddraw.report8BitMode",          false);
    this->mask8BitModes           = config.getOption<bool>("ddraw.mask8BitModes",           false);
    this->mask32BitModes          = config.getOption<bool>("ddraw.mask32BitModes",          false);
    this->viewportZCorrection     = config.getOption<bool>("ddraw.viewportZCorrection",     false);
    this->forceLegacyBuffers      = config.getOption<bool>("ddraw.forceLegacyBuffers",      false);
    this->cpuProcessVertices      = config.getOption<bool>("ddraw.cpuProcessVertices",       true);
    this->ignoreDisplayModes      = config.getOption<bool>("ddraw.ignoreDisplayModes",      false);
    this->preserveAspectRatio     = config.getOption<bool>("ddraw.preserveAspectRatio",      true);
    this->forceLegacyPresent      = config.getOption<bool>("ddraw.forceLegacyPresent",      false);
    this->ignoreWindowedPresent   = config.getOption<bool>("ddraw.ignoreWindowedPresent",   false);
    this->systemMemoryShadow      = config.getOption<bool>("ddraw.systemMemoryShadow",       true);
    this->forceRTFlip             = config.getOption<bool>("ddraw.forceRTFlip",             false);
    this->forceDCForwarding       = config.getOption<bool>("ddraw.forceDCForwarding",       false);
    this->emulateFrontBuffer      = config.getOption<bool>("ddraw.emulateFrontBuffer",      false);
    this->ignoreGammaRamp         = config.getOption<bool>("ddraw.ignoreGammaRamp",         false);
    this->forceProxiedGammaRamp   = config.getOption<bool>("ddraw.forceProxiedGammaRamp",   false);
    this->autoGenMipMaps          = config.getOption<bool>("ddraw.autoGenMipMaps",          false);
    this->deviceResourceSharing   = config.getOption<bool>("ddraw.deviceResourceSharing",   false);
    this->reportFreeTextureMemory = config.getOption<bool>("ddraw.reportFreeTextureMemory",  true);
    this->colorKeyMasking         = config.getOption<bool>("ddraw.colorKeyMasking",         false);
    this->legacyDeviceNames       = config.getOption<bool>("ddraw.legacyDeviceNames",       false);
    this->nonLocalVideoMemory     = config.getOption<bool>("ddraw.nonLocalVideoMemory",      true);
    this->inverseLodBiasScale     = config.getOption<bool>("ddraw.inverseLodBiasScale",     false);
    this->robustTextureLifeCycle  = config.getOption<bool>("ddraw.robustTextureLifeCycle",  false);
    this->supportOverlays         = config.getOption<bool>("ddraw.supportOverlays",          true);
    this->apitraceMode            = config.getOption<bool>("ddraw.apitraceMode",            false);

    std::string backBufferResizeStr = Config::toLower(config.getOption<std::string>("ddraw.backBufferResize", "false"));
    if (backBufferResizeStr == "true") {
      this->backBufferResize = BackBufferResize::Enabled;
    } else if (backBufferResizeStr == "forced") {
      this->backBufferResize = BackBufferResize::Forced;
    } else {
      this->backBufferResize = BackBufferResize::Disabled;
    }

    std::string alternatePixelCenterStr = Config::toLower(config.getOption<std::string>("ddraw.alternatePixelCenter", "false"));
    if (alternatePixelCenterStr == "true") {
      this->alternatePixelCenter = AlternatePixelCenter::Enabled;
    } else if (alternatePixelCenterStr == "legacy") {
      this->alternatePixelCenter = AlternatePixelCenter::Legacy;
    } else {
      this->alternatePixelCenter = AlternatePixelCenter::Disabled;
    }

    std::string legacyPresentGuardStr = Config::toLower(config.getOption<std::string>("ddraw.legacyPresentGuard", "auto"));
    if (legacyPresentGuardStr == "strict") {
      this->legacyPresentGuard = D3DLegacyPresentGuard::Strict;
    } else if (legacyPresentGuardStr == "disabled") {
      this->legacyPresentGuard = D3DLegacyPresentGuard::Disabled;
    } else {
      this->legacyPresentGuard = D3DLegacyPresentGuard::Auto;
    }

    std::string emulateFSAAStr = Config::toLower(config.getOption<std::string>("ddraw.emulateFSAA", "false"));
    if (emulateFSAAStr == "true") {
      this->emulateFSAA = FSAAEmulation::Enabled;
    } else if (emulateFSAAStr == "forced") {
      this->emulateFSAA = FSAAEmulation::Forced;
    } else {
      this->emulateFSAA = FSAAEmulation::Disabled;
    }
  };

}
