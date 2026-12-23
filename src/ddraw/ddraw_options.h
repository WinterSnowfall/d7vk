#pragma once

#include "ddraw_include.h"

#include "../util/config/config.h"
#include "../util/util_math.h"

namespace dxvk {

  enum class BackBufferResize {
    Disabled,
    Enabled,
    Forced
  };

  enum class AlternatePixelCenter {
    Disabled,
    Enabled,
    Legacy
  };

  enum class D3DLegacyPresentGuard {
    Auto,
    Disabled,
    Strict
  };

  enum class FSAAEmulation {
    Disabled,
    Enabled,
    Forced
  };

  struct D3DOptions {

    D3DOptions() {};

    D3DOptions(const Config& config);

    /// Report a 3dfx Voodoo card to signal support for the Glide API
    bool glideCompatibilityMode;

    /// Enforces the use of DDSCL_MULTITHREADED
    bool forceMultiThreaded;

    /// Use SWVP mode for all D3D9 devices
    bool forceSWVP;

    /// Enforce legacy/traditional DDraw mode dimension limits
    bool forceLegacyModeFilter;

    /// Only report modes with 4:3 and 5:4 aspect ratios
    bool forceLegacyAspectRatio;

    /// Sorts modes descending by bit depth (Win9x compatible)
    bool alternateModeOrdering;

    /// Don't report display modes with under 60 Hz refresh rates
    bool maskLowRefreshRateModes;

    /// Resize the current window to fit the back buffer before flips
    bool forceWindowResize;

    /// Use MANAGED vertex buffers instead of DEFAULT vertex buffers
    bool managedVertexBuffers;

    /// Advertise support for R3G3B2
    bool supportR3G3B2;

    /// Advertise support for D16
    bool supportD16;

    /// Advertise support for any 32-bit bitmask depth foramts
    bool support32BitDepth;

    /// Replaces any use of D32 with D24X8
    bool useD24X8forD32;

    /// Replaces any use of D24X8 with D16
    bool useD16forD24X8;

    /// Reports 8-bit color instead of 32-bit for the current mode
    bool report8BitMode;

    /// Report any 8-bit display modes as being 16-bit
    bool mask8BitModes;

    /// Report any 32-bit display modes as being 16-bit
    bool mask32BitModes;

    /// Always use 0.0f and 1.0f as viewport Z values
    bool viewportZCorrection;

    /// Respect DISCARD only on DYNAMIC + WRITEONLY buffers
    bool forceLegacyBuffers;

    /// Process vertices on the CPU, instead of relaying to D3D9
    bool cpuProcessVertices;

    /// Ignore any display mode setting done by the application
    bool ignoreDisplayModes;

    /// Preserve the current aspect ratio during back buffer resize
    bool preserveAspectRatio;

    /// Blits back to the proxied flippable surface and back again for presentation
    bool forceLegacyPresent;

    /// Don't use the standard windowed presentation path
    bool ignoreWindowedPresent;

    /// Creates shadow surfaces in system memory, which usually speeds up locking but might cause issues
    bool systemMemoryShadow;

    /// Explicitly flip the RT swapchain, even if the primary surface is not part of it
    bool forceRTFlip;

    /// Forwards all DC operations to D3D9 surfaces
    bool forceDCForwarding;

    /// Emulate an explicit D3D9 front buffer by uploading its content from DDraw
    bool emulateFrontBuffer;

    /// Ignore any application set gamma ramp
    bool ignoreGammaRamp;

    /// Always use the DDraw swapchain to set the gamma ramp
    bool forceProxiedGammaRamp;

    /// Automatically generate all texture mip maps on the GPU
    bool autoGenMipMaps;

    /// Allow cross-device resource (surfaces/textures) use
    bool deviceResourceSharing;

    /// Reports an estimated free texture memory amount or simply reports 0
    bool reportFreeTextureMemory;

    /// Masks the color key values based on surface format color depth
    bool colorKeyMasking;

    /// Enumerate with legacy/official implementation device names
    bool legacyDeviceNames;

    /// Expose the D3DDEVCAPS_TEXTURENONLOCALVIDMEM device cap
    bool nonLocalVideoMemory;

    /// Inverses the effect of LOD bias values, as per early D3D documentation
    bool inverseLodBiasScale;

    /// Be adamant about keeping all texture backing surfaces alive
    bool robustTextureLifeCycle;

    /// Allow the creation of overlay surfaces
    bool supportOverlays;

    /// Extends features and relaxes validations to enable apitrace debugging
    bool apitraceMode;

    /// Resize the back buffer to the current display mode size
    BackBufferResize backBufferResize;

    /// Half-texel correction offset for X/Y vertex position
    AlternatePixelCenter alternatePixelCenter;

    /// By default guards against legacy presents while inside of a scene
    D3DLegacyPresentGuard legacyPresentGuard;

    /// Uses supported MSAA up to 4x to emulate FSAA
    FSAAEmulation emulateFSAA;

  };

}
