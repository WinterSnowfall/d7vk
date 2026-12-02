#include "ddraw2_interface.h"

#include "../d3d_common_device.h"

#include "../ddraw_clipper.h"
#include "../ddraw_palette.h"

#include "../ddraw/ddraw_surface.h"
#include "../ddraw4/ddraw4_interface.h"
#include "../ddraw7/ddraw7_interface.h"

#include "../d3d3/d3d3_interface.h"
#include "../d3d5/d3d5_interface.h"
#include "../d3d6/d3d6_interface.h"

namespace dxvk {

  DDraw2Interface::DDraw2Interface(
        DDrawCommonInterface* commonIntf,
        Com<IDirectDraw2>&& proxyIntf)
    : DDrawWrappedObject<IUnknown, IDirectDraw2>(nullptr, std::move(proxyIntf))
    , m_commonIntf ( commonIntf ) {
    // Hold a reference to the parent IDirectDraw object, since
    // it is needed to be able to create surfaces from this interface
    if (likely(commonIntf->GetDDInterface() != nullptr)) {
      m_parentIntf = commonIntf->GetDDInterface();
    } else {
      // Manually retrieve an IDirectDraw parent object if it doesn't otherwise exist,
      // which can happen if this interface is created directly from an IDirectDraw4 origin
      Com<IDirectDraw> ppvProxyObject;
      HRESULT hr = m_proxy->QueryInterface(__uuidof(IDirectDraw), reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        throw DxvkError("DDraw2Interface: ERROR! Failed to retrieve a parent IDirectDraw interface!");

      // If this fails, we'll catch it in the DDraw2Interface creation call
      m_parentIntf = new DDrawInterface(m_commonIntf.ptr(), std::move(ppvProxyObject));
    }

    // Note: IDirectDraw2 can never be the origin interface

    m_commonIntf->SetDD2Interface(this);
  }

  DDraw2Interface::~DDraw2Interface() {
    m_commonIntf->SetDD2Interface(nullptr);
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::QueryInterface(REFIID riid, void** ppvObject) {
    if (unlikely(ppvObject == nullptr))
      return E_POINTER;

    InitReturnPtr(ppvObject);

    // Standard way of getting a DDraw interface
    if (riid == __uuidof(IDirectDraw)) {
      if (m_commonIntf->GetDDInterface() != nullptr)
        return m_commonIntf->GetDDInterface()->QueryInterface(riid, ppvObject);

      Com<IDirectDraw> ppvProxyObject;
      HRESULT hr = m_proxy->QueryInterface(riid, reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        return hr;

      Com<DDrawInterface> ddrawIntf;
      try {
        ddrawIntf = new DDrawInterface(m_commonIntf.ptr(), std::move(ppvProxyObject));
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return DDERR_GENERIC;
      }

      *ppvObject = ddrawIntf.ref();

      return S_OK;
    }
    // Standard way of getting a DDraw4 interface
    if (unlikely(riid == __uuidof(IDirectDraw4))) {
      if (m_commonIntf->GetDD4Interface() != nullptr)
        return m_commonIntf->GetDD4Interface()->QueryInterface(riid, ppvObject);

      Com<IDirectDraw4> ppvProxyObject;
      HRESULT hr = m_proxy->QueryInterface(riid, reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        return hr;

      Com<DDraw4Interface> ddraw4Intf;
      try {
        ddraw4Intf = new DDraw4Interface(m_commonIntf.ptr(), std::move(ppvProxyObject));
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return DDERR_GENERIC;
      }

      *ppvObject = ddraw4Intf.ref();

      return S_OK;
    }
    // Legacy way of getting a DDraw7 interface
    if (unlikely(riid == __uuidof(IDirectDraw7))) {
      if (m_commonIntf->GetDD7Interface() != nullptr)
        return m_commonIntf->GetDD7Interface()->QueryInterface(riid, ppvObject);

      Com<IDirectDraw7> ppvProxyObject;
      HRESULT hr = m_proxy->QueryInterface(riid, reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        return hr;

      Com<DDraw7Interface> ddraw7Intf;
      try {
        ddraw7Intf = new DDraw7Interface(m_commonIntf.ptr(), std::move(ppvProxyObject));
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return DDERR_GENERIC;
      }

      *ppvObject = ddraw7Intf.ref();

      return S_OK;
    }
    // Standard way of retrieving a D3D3 interface
    if (riid == __uuidof(IDirect3D)) {
      if (m_commonIntf->GetDDInterface() != nullptr)
        return m_commonIntf->GetDDInterface()->QueryInterface(riid, ppvObject);

      Com<D3D3Interface> d3d3Intf;
      try {
        d3d3Intf = new D3D3Interface(nullptr, m_commonIntf.ptr(), this);
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return DDERR_GENERIC;
      }

      m_commonIntf->SetD3D3Interface(d3d3Intf.ptr());
      *ppvObject = d3d3Intf.ref();

      return S_OK;
    }
    // Standard way of retrieving a D3D5 interface
    if (riid == __uuidof(IDirect3D2)) {
      if (m_commonIntf->GetDDInterface() != nullptr)
        return m_commonIntf->GetDDInterface()->QueryInterface(riid, ppvObject);

      Com<D3D5Interface> d3d5Intf;
      try {
        d3d5Intf = new D3D5Interface(nullptr, m_commonIntf.ptr(), this);
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return DDERR_GENERIC;
      }

      *ppvObject = d3d5Intf.ref();

      return S_OK;
    }
    // Standard way of retrieving a D3D6 interface
    if (unlikely(riid == __uuidof(IDirect3D3))) {
      Com<D3D6Interface> d3d6Intf;
      try {
        d3d6Intf = new D3D6Interface(nullptr, m_commonIntf.ptr(), this);
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return DDERR_GENERIC;
      }

      *ppvObject = d3d6Intf.ref();

      return S_OK;
    }
    // Quite a lot of games query for this IID during intro playback
    if (unlikely(riid == GUID_IAMMediaStream)) {
      return m_proxy->QueryInterface(riid, ppvObject);
    }
    // Also seen queried by some games, such as V-Rally 2: Expert Edition
    if (unlikely(riid == GUID_IMediaStream)) {
      return m_proxy->QueryInterface(riid, ppvObject);
    }

    if (likely(riid == __uuidof(IUnknown)
            || riid == __uuidof(IDirectDraw2))) {
      *ppvObject = ref(this);
      return S_OK;
    }

    Logger::warn("DDraw2Interface::QueryInterface: Unknown interface query");
    Logger::warn(str::format(riid));
    return E_NOINTERFACE;
  }

  // The documentation states: "The IDirectDraw2::Compact method is not currently implemented."
  HRESULT STDMETHODCALLTYPE DDraw2Interface::Compact() {
    return DDERR_UNSUPPORTED;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::CreateClipper(DWORD dwFlags, LPDIRECTDRAWCLIPPER *lplpDDClipper, IUnknown *pUnkOuter) {
    if (unlikely(lplpDDClipper == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpDDClipper);

    Com<IDirectDrawClipper> lplpDDClipperProxy;
    HRESULT hr = m_proxy->CreateClipper(dwFlags, &lplpDDClipperProxy, pUnkOuter);
    if (unlikely(FAILED(hr)))
      return hr;

    *lplpDDClipper = ref(new DDrawClipper(m_commonIntf.ptr(), std::move(lplpDDClipperProxy), this));

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::CreatePalette(DWORD dwFlags, LPPALETTEENTRY lpColorTable, LPDIRECTDRAWPALETTE *lplpDDPalette, IUnknown *pUnkOuter) {
    if (unlikely(lplpDDPalette == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpDDPalette);

    Com<IDirectDrawPalette> lplpDDPaletteProxy;
    HRESULT hr = m_proxy->CreatePalette(dwFlags, lpColorTable, &lplpDDPaletteProxy, pUnkOuter);
    if (unlikely(FAILED(hr)))
      return hr;

    // Palettes created from IDirectDraw and IDirectDraw2 do not ref their parent interfaces
    *lplpDDPalette = ref(new DDrawPalette(std::move(lplpDDPaletteProxy), nullptr));

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::CreateSurface(LPDDSURFACEDESC lpDDSurfaceDesc, LPDIRECTDRAWSURFACE *lplpDDSurface, IUnknown *pUnkOuter) {
    // The cooperative level is always checked first
    if (unlikely(!m_commonIntf->IsCooperativeLevelSet()))
      return DDERR_NOCOOPERATIVELEVELSET;

    if (unlikely(lpDDSurfaceDesc == nullptr || lplpDDSurface == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpDDSurface);

    const D3DOptions* d3dOptions = m_commonIntf->GetOptions();

    if (likely(lpDDSurfaceDesc->dwFlags & DDSD_CAPS)) {
      // Disabling support for overlays fixes issues with intro
      // video playback in games such as NFS: Porsche Unleashed
      if (unlikely((lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_OVERLAY)
                 && !d3dOptions->supportOverlays)) {
        Logger::info("DDraw2Interface::CreateSurface: Overlay support is disabled, skipping");
        return DDERR_UNSUPPORTED;
      }

      // Because we are removing the DDSCAPS_WRITEONLY flag below, we need
      // to first validate the combinations that would otherwise cause issues
      HRESULT hr = ValidateSurfaceFlags(lpDDSurfaceDesc);
      if (unlikely(FAILED(hr)))
        return hr;

      // We need to ensure we can always read from surfaces for upload to
      // D3D9, so always strip the DDSCAPS_WRITEONLY flag on creation
      lpDDSurfaceDesc->ddsCaps.dwCaps &= ~DDSCAPS_WRITEONLY;
    }

    if (likely(lpDDSurfaceDesc->dwFlags & DDSD_PIXELFORMAT)) {
      // WineD3D will fail to create 8-bit texture surfaces at times, for whatever reason...
      if (unlikely((lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_TEXTURE)
               &&  (lpDDSurfaceDesc->ddpfPixelFormat.dwFlags & DDPF_RGB)
               &&   lpDDSurfaceDesc->ddpfPixelFormat.dwRGBBitCount == 8
               && !(lpDDSurfaceDesc->ddpfPixelFormat.dwFlags & DDPF_PALETTEINDEXED8))) {
        static bool s_8bitTextureWarningShown;

        if (!std::exchange(s_8bitTextureWarningShown, true))
          Logger::warn("DDraw2Interface::CreateSurface: Use of potentially unsupported 8-bit texture surface");
      }

      // Work around a WineD3D bug/limitation that prevents
      // read back from L6V5U5 and X8L8V8U8 video memory surfaces
      //
      // Note: Doing this for other surfaces/formats is a bad idea,
      // because some games expect these flags to remain in place, and
      // may crash in case they find that's not the case
      if (unlikely((lpDDSurfaceDesc->ddpfPixelFormat.dwFlags == (DDPF_BUMPDUDV | DDPF_BUMPLUMINANCE))
                && (lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY))) {
        Logger::debug("DDraw2Interface::CreateSurface: Video memory DDPF_BUMPLUMINANCE surface");
        lpDDSurfaceDesc->ddsCaps.dwCaps &= ~DDSCAPS_VIDEOMEMORY &
                                           ~DDSCAPS_LOCALVIDMEM &
                                           ~DDSCAPS_NONLOCALVIDMEM;
        lpDDSurfaceDesc->ddsCaps.dwCaps |= DDSCAPS_SYSTEMMEMORY;
      }

      if (unlikely(lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_ZBUFFER)) {
        if (unlikely(d3dOptions->useD16forD24X8
                  && lpDDSurfaceDesc->ddpfPixelFormat.dwZBitMask == 0xFFFFFF
                  && lpDDSurfaceDesc->ddpfPixelFormat.dwStencilBitMask == 0x0)) {
          // Games such as Need for Speed: Porsche are broken with 32-bit color
          // on night tracks with "projected" lights, because they clearly were
          // designed with 16-bit Z buffers in mind. Fix it up by silently swapping
          // D16 for D24X8 on depth stencil creation.
          Logger::debug("DDraw2Interface::CreateSurface: Using D16 instead of D24X8");
          lpDDSurfaceDesc->ddpfPixelFormat.dwZBufferBitDepth = 16;
          lpDDSurfaceDesc->ddpfPixelFormat.dwZBitMask = 0xFFFF;
        } else if (unlikely(lpDDSurfaceDesc->ddpfPixelFormat.dwZBitMask == 0xFFFFFFFF)) {
          if (d3dOptions->useD24X8forD32) {
            // In case of up-front unsupported and unadvertised D32 depth stencil use,
            // replace it with D24X8, as some games, such as Sacrifice, rely on it
            // to properly enable 32-bit display modes (and revert to 16-bit otherwise)
            Logger::debug("DDraw2Interface::CreateSurface: Using D24X8 instead of D32");
            lpDDSurfaceDesc->ddpfPixelFormat.dwZBitMask = 0xFFFFFF;
          } else {
            Logger::warn("DDraw2Interface::CreateSurface: Use of unsupported D32");
          }
        }
      }
    }

    Com<IDirectDrawSurface> ddrawSurfaceProxied;
    HRESULT hr = m_proxy->CreateSurface(lpDDSurfaceDesc, &ddrawSurfaceProxied, pUnkOuter);
    // Some games simply try creating surfaces with various formats until something works...
    if (unlikely(FAILED(hr)))
      return hr;

    try {
      // Surfaces created from IDirectDraw and IDirectDraw2 do not ref their parent interfaces
      Com<DDrawSurface> surface = new DDrawSurface(nullptr, std::move(ddrawSurfaceProxied),
                                                   m_commonIntf->GetDDInterface(), nullptr, false);

      DDrawCommonSurface* commonSurf = surface->GetCommonSurface();
      if (unlikely(commonSurf->IsPrimarySurface()))
        m_commonIntf->SetPrimarySurface(commonSurf);

      *lplpDDSurface = surface.ref();
    } catch (const DxvkError& e) {
      Logger::err(e.message());
      return DDERR_GENERIC;
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::DuplicateSurface(LPDIRECTDRAWSURFACE lpDDSurface, LPDIRECTDRAWSURFACE *lplpDupDDSurface) {
    if (unlikely(lpDDSurface == nullptr || lplpDupDDSurface == nullptr))
      return DDERR_CANTDUPLICATE;

    InitReturnPtr(lplpDupDDSurface);

    if (unlikely(!DDrawCommonInterface::IsWrappedSurface(lpDDSurface))) {
      Logger::err("DDraw2Interface::DuplicateSurface: Received an unwrapped surface");
      return DDERR_CANTDUPLICATE;
    }

    DDrawSurface* ddrawSurface = static_cast<DDrawSurface*>(lpDDSurface);

    Com<IDirectDrawSurface> dupSurface;
    HRESULT hr = m_proxy->DuplicateSurface(ddrawSurface->GetProxied(), &dupSurface);
    if (unlikely(FAILED(hr)))
      return hr;

    try {
      *lplpDupDDSurface = ref(new DDrawSurface(nullptr, std::move(dupSurface),
                                               m_commonIntf->GetDDInterface(), nullptr, false));
    } catch (const DxvkError& e) {
      Logger::err(e.message());
      return DDERR_GENERIC;
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::EnumDisplayModes(DWORD dwFlags, LPDDSURFACEDESC lpDDSurfaceDesc, LPVOID lpContext, LPDDENUMMODESCALLBACK lpEnumModesCallback) {
    if (unlikely(lpEnumModesCallback == nullptr))
      return DDERR_INVALIDPARAMS;

    if (unlikely(dwFlags & DDEDM_STANDARDVGAMODES)) {
      static bool s_standardVGAModesWarningShown;

      if (!std::exchange(s_standardVGAModesWarningShown, true))
        Logger::warn("DDraw2Interface::EnumDisplayModes: Unhandled flag DDEDM_STANDARDVGAMODES");
    }

    const bool filterDisplayModes = lpDDSurfaceDesc != nullptr;

    HRESULT hr = DDENUMRET_OK;

    for (auto& displayMode : m_commonIntf->GetDisplayModes(dwFlags & DDEDM_REFRESHRATES)) {
      if (hr != DDENUMRET_OK)
        break;

      // Filter the available modes if we are required to do so
      if (unlikely(filterDisplayModes)) {
        if ((lpDDSurfaceDesc->dwFlags & DDSD_WIDTH) && lpDDSurfaceDesc->dwWidth != displayMode.dwWidth)
          continue;
        if ((lpDDSurfaceDesc->dwFlags & DDSD_HEIGHT) && lpDDSurfaceDesc->dwHeight != displayMode.dwHeight)
          continue;
        if ((lpDDSurfaceDesc->dwFlags & DDSD_PIXELFORMAT) && lpDDSurfaceDesc->ddpfPixelFormat.dwRGBBitCount !=
                                                             displayMode.ddpfPixelFormat.dwRGBBitCount)
          continue;
        if ((lpDDSurfaceDesc->dwFlags & DDSD_REFRESHRATE) && lpDDSurfaceDesc->dwRefreshRate != displayMode.dwRefreshRate)
          continue;
      }

      DDSURFACEDESC returnDisplayMode;
      memcpy(&returnDisplayMode, &displayMode, sizeof(DDSURFACEDESC));
      returnDisplayMode.dwSize = sizeof(DDSURFACEDESC);
      hr = lpEnumModesCallback(&returnDisplayMode, lpContext);
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::EnumSurfaces(DWORD dwFlags, LPDDSURFACEDESC lpDDSD, LPVOID lpContext, LPDDENUMSURFACESCALLBACK lpEnumSurfacesCallback) {
    if (unlikely(m_commonIntf->GetDDInterface() == nullptr)) {
      Logger::err("DDraw2Interface::EnumSurfaces: Found no valid parent interface");
      return DDERR_UNSUPPORTED;
    }

    return m_commonIntf->GetDDInterface()->EnumSurfaces(dwFlags, lpDDSD, lpContext, lpEnumSurfacesCallback);
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::FlipToGDISurface() {
    DDrawCommonSurface* ps = m_commonIntf->GetPrimarySurface();

    // A primary surface must exist for a GDI flip to be possible
    if (unlikely(ps == nullptr))
      return DDERR_NOTFOUND;

    if (unlikely(!ps->IsFlippable()))
      return DDERR_NOTFLIPPABLE;

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetCaps(LPDDCAPS lpDDDriverCaps, LPDDCAPS lpDDHELCaps) {
    if (unlikely(lpDDDriverCaps == nullptr && lpDDHELCaps == nullptr))
      return DDERR_INVALIDPARAMS;

    // Interstate '76 sends invalid dwSizes part of the structs,
    // and that explodes in Wine, so validate it before proxying
    if (unlikely(lpDDDriverCaps != nullptr && !IsValidDDrawCapsSize(lpDDDriverCaps->dwSize)))
      return DDERR_INVALIDPARAMS;

    if (unlikely(lpDDHELCaps != nullptr && !IsValidDDrawCapsSize(lpDDHELCaps->dwSize)))
      return DDERR_INVALIDPARAMS;

    HRESULT hr = m_proxy->GetCaps(lpDDDriverCaps, lpDDHELCaps);
    if (unlikely(FAILED(hr)))
      return hr;

    static constexpr DWORD Megabytes = 1024 * 1024;
    static constexpr DWORD MaxMemory = ddrawCaps::MaxTextureMemory * Megabytes;
    static constexpr DWORD ReservedMemory = ddrawCaps::ReservedTextureMemory * Megabytes;

    const D3DOptions* d3dOptions = m_commonIntf->GetOptions();
    // Properly fill in the dwVidMemTotal / dwVidMemFree fields
    DWORD total9 = 0u;
    DWORD free9  = 0u;

    D3DCommonDevice* commonD3DDevice = m_commonIntf->GetCommonD3DDevice();
    if (likely(commonD3DDevice != nullptr)) {
      d3d9::IDirect3DDevice9* d3d9Device = commonD3DDevice->GetD3D9Device();

      total9 = static_cast<DWORD>(commonD3DDevice->GetTotalTextureMemory());
      free9  = static_cast<DWORD>(d3d9Device->GetAvailableTextureMem());

      if (likely(total9 >= MaxMemory)) {
        const DWORD delta = total9 - MaxMemory;
        total9 = MaxMemory - ReservedMemory;
        free9 = free9 > delta + ReservedMemory ? free9 - (delta + ReservedMemory) : 0u;
      }

      //Logger::debug(str::format("DDraw2Interface::GetCaps: Total: ", total9));
      //Logger::debug(str::format("DDraw2Interface::GetCaps: Free : ", free9));
    } else {
      const DWORD total5 = lpDDDriverCaps != nullptr ? lpDDDriverCaps->dwVidMemTotal : 0u;
      const DWORD free5  = lpDDDriverCaps != nullptr ? lpDDDriverCaps->dwVidMemFree  : 0u;

      //Logger::debug(str::format("DDraw2Interface::GetCaps: DDraw Total: ", total5));
      //Logger::debug(str::format("DDraw2Interface::GetCaps: DDraw Free : ", free5));

      if (unlikely(total5 < MaxMemory)) {
        total9 = total5;
        free9 = free5;
      } else {
        const DWORD delta = total5 - MaxMemory;
        total9 = MaxMemory - ReservedMemory;
        free9 = free5 > delta + ReservedMemory ? free5 - (delta + ReservedMemory) : 0u;
      }

      //Logger::debug(str::format("DDraw2Interface::GetCaps: Total: ", total9));
      //Logger::debug(str::format("DDraw2Interface::GetCaps: Free : ", free9));
    }

    if (lpDDDriverCaps != nullptr) {
      lpDDDriverCaps->dwZBufferBitDepths = d3dOptions->supportD16 ? DDBD_16 | DDBD_24 : DDBD_24;
      lpDDDriverCaps->dwVidMemTotal = total9;
      lpDDDriverCaps->dwVidMemFree  = d3dOptions->reportFreeTextureMemory ? free9 : 0u;
      lpDDDriverCaps->dwNumFourCCCodes = ddrawCaps::NumberOfFOURCCCodes;
    }
    if (lpDDHELCaps != nullptr) {
      lpDDHELCaps->dwZBufferBitDepths = d3dOptions->supportD16 ? DDBD_16 | DDBD_24 : DDBD_24;
      lpDDHELCaps->dwVidMemTotal = total9;
      lpDDHELCaps->dwVidMemFree  = d3dOptions->reportFreeTextureMemory ? free9 : 0u;
      lpDDHELCaps->dwNumFourCCCodes = ddrawCaps::NumberOfFOURCCCodes;
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetDisplayMode(LPDDSURFACEDESC lpDDSurfaceDesc) {
    if (unlikely(lpDDSurfaceDesc == nullptr))
      return DDERR_INVALIDPARAMS;

    d3d9::IDirect3D9* d3d9Intf = m_commonIntf->GetD3D9Interface();

    d3d9::D3DDISPLAYMODE displayMode9;
    d3d9Intf->GetAdapterDisplayMode(0, &displayMode9);

    const D3DOptions* d3dOptions = m_commonIntf->GetOptions();

    const DWORD currentDisplayModeBitDepth = DDrawCommonInterface::GetDisplayModeBitDepth();
    const bool shouldMask8BitMode  = currentDisplayModeBitDepth == 8u  && d3dOptions->mask8BitModes;
    const bool shouldMask32BitMode = currentDisplayModeBitDepth == 32u && d3dOptions->mask32BitModes;
    const DWORD displayModeBitDepth = !shouldMask8BitMode && !shouldMask32BitMode ?
                                      currentDisplayModeBitDepth : 16u;

    DDSURFACEDESC displayMode = { };
    displayMode.dwSize = sizeof(DDSURFACEDESC);
    displayMode.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_REFRESHRATE | DDSD_PIXELFORMAT;
    displayMode.dwWidth = displayMode9.Width;
    displayMode.dwHeight = displayMode9.Height;
    displayMode.dwRefreshRate = displayMode9.RefreshRate;
    displayMode.ddpfPixelFormat = GetPixelFormatForBitDepth(displayModeBitDepth);
    displayMode.lPitch = displayMode9.Width * (displayMode.ddpfPixelFormat.dwRGBBitCount / 8u);

    *lpDDSurfaceDesc = displayMode;

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetFourCCCodes(LPDWORD lpNumCodes, LPDWORD lpCodes) {
    if (likely(lpNumCodes != nullptr && lpCodes != nullptr)) {
      const uint32_t copyNumCodes = std::min<uint32_t>(ddrawCaps::NumberOfFOURCCCodes, *lpNumCodes);
      for (uint32_t i = 0; i < copyNumCodes; i++) {
        lpCodes[i] = ddrawCaps::SupportedFourCCs[i];
      }
    }

    if (lpNumCodes != nullptr)
      *lpNumCodes = ddrawCaps::NumberOfFOURCCCodes;

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetGDISurface(LPDIRECTDRAWSURFACE *lplpGDIDDSurface) {
    if (unlikely(lplpGDIDDSurface == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpGDIDDSurface);

    Com<IDirectDrawSurface> gdiSurfaceProxied;
    HRESULT hr = m_proxy->GetGDISurface(&gdiSurfaceProxied);
    if (unlikely(FAILED(hr)))
      return hr;

    if (unlikely(DDrawCommonInterface::IsWrappedSurface(gdiSurfaceProxied.ptr()))) {
      *lplpGDIDDSurface = gdiSurfaceProxied.ref();
    } else {
      try {
        Com<DDrawSurface> gdiSurface = new DDrawSurface(nullptr, std::move(gdiSurfaceProxied),
                                                        m_commonIntf->GetDDInterface(), nullptr, false);
        gdiSurface->GetCommonSurface()->SetIsGDISurface(true);

        *lplpGDIDDSurface = gdiSurface.ref();
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return DDERR_GENERIC;
      }
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetMonitorFrequency(LPDWORD lpdwFrequency) {
    if (unlikely(lpdwFrequency == nullptr))
      return DDERR_INVALIDPARAMS;

    d3d9::IDirect3D9* d3d9Intf = m_commonIntf->GetD3D9Interface();

    d3d9::D3DDISPLAYMODE displayMode9;
    d3d9Intf->GetAdapterDisplayMode(0, &displayMode9);

    *lpdwFrequency = displayMode9.RefreshRate;

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetScanLine(LPDWORD lpdwScanLine) {
    return m_proxy->GetScanLine(lpdwScanLine);
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetVerticalBlankStatus(LPBOOL lpbIsInVB) {
    if (unlikely(lpbIsInVB == nullptr))
      return DDERR_INVALIDPARAMS;

    D3DCommonDevice* commonD3DDevice = m_commonIntf->GetCommonD3DDevice();

    if (commonD3DDevice == nullptr)
      return m_proxy->GetVerticalBlankStatus(lpbIsInVB);

    static bool isInVB = false;
    // Use an alternating pattern here, since some games will, for whatever
    // reason, use this call to wait for a VBlank to happen while others
    // will wait for a VBlank interval to pass before they continue
    *lpbIsInVB = std::exchange(isInVB, !isInVB);

    return DD_OK;
  }

  // Should technically always return DDERR_ALREADYINITIALIZED, unless the
  // interface is created via IClassFactory, however Requiem: Avenging Angel
  // expects it to work on a regular interface too, after initially creating
  // and releasing an interface through IClassFactory (but never initializing it).
  // On native DDraw the initial interface most likely gets reused. In practice,
  // applications that don't use IClassFactory won't call this, so keep it simple.
  HRESULT STDMETHODCALLTYPE DDraw2Interface::Initialize(GUID* lpGUID) {
    if (unlikely(m_commonIntf->IsInitialized()))
      return DDERR_ALREADYINITIALIZED;

    m_commonIntf->MarkAsInitialized();

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::RestoreDisplayMode() {
    HRESULT hr = m_proxy->RestoreDisplayMode();
    if (unlikely(FAILED(hr)))
      return hr;

    DDrawCommonInterface::RestoreDisplayModeBitDepth();

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::SetCooperativeLevel(HWND hWnd, DWORD dwFlags) {
    // DDSCL_CREATEDEVICEWINDOW doesn't appear to behave properly in
    // Wine, so use the cached hWnd to set the device window instead
    if (unlikely((dwFlags & DDSCL_CREATEDEVICEWINDOW) && hWnd == nullptr
               && m_commonIntf->GetHWND() != nullptr)) {
      dwFlags &= ~DDSCL_CREATEDEVICEWINDOW;
      dwFlags |= DDSCL_SETDEVICEWINDOW;
      hWnd = m_commonIntf->GetHWND();
    }

    HRESULT hr = m_proxy->SetCooperativeLevel(hWnd, dwFlags);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonIntf->SetCooperativeLevel(hWnd, dwFlags);

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::SetDisplayMode(DWORD dwWidth, DWORD dwHeight, DWORD dwBPP, DWORD dwRefreshRate, DWORD dwFlags) {
    Logger::debug(str::format("DDraw2Interface::SetDisplayMode: ", dwWidth, "x", dwHeight, ":", dwBPP, "@", dwRefreshRate));

    const D3DOptions* d3dOptions = m_commonIntf->GetOptions();

    if (likely(!d3dOptions->ignoreDisplayModes)) {
      HRESULT hr = m_proxy->SetDisplayMode(dwWidth, dwHeight, dwBPP, dwRefreshRate, dwFlags);
      if (unlikely(FAILED(hr)))
        return hr;

      // Track the display mode bit depth, because Vulkan will only
      // ever see 32-bit, since we are operating in windowed mode
      DDrawCommonInterface::SetDisplayModeBitDepth(dwBPP);

      if (unlikely(dwBPP == 8u)) {
        static bool s_8bitDisplayModeWarningShown;

        if (!std::exchange(s_8bitDisplayModeWarningShown, true))
          Logger::warn("DDraw2Interface::SetDisplayMode: Use of unsupported 8-bit mode");
      }

      DDrawCommonSurface* ps = m_commonIntf->GetPrimarySurface();

      if (likely(ps != nullptr))
        ps->RefreshSurfaceDescripton(true);
    }

    if (d3dOptions->backBufferResize) {
      const bool exclusiveMode = m_commonIntf->GetCooperativeLevel() & DDSCL_EXCLUSIVE;

      // Ignore any mode size dimensions when in windowed present mode
      if (exclusiveMode) {
        DDrawModeSize* modeSize = m_commonIntf->GetModeSize();
        if (modeSize->width != dwWidth || modeSize->height != dwHeight) {
          modeSize->width  = dwWidth;
          modeSize->height = dwHeight;
        }
      }
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::WaitForVerticalBlank(DWORD dwFlags, HANDLE hEvent) {
    if (unlikely(dwFlags & DDWAITVB_BLOCKBEGINEVENT))
      return DDERR_UNSUPPORTED;

    D3DCommonDevice* commonD3DDevice = m_commonIntf->GetCommonD3DDevice();

    if (unlikely(commonD3DDevice == nullptr))
      return m_proxy->WaitForVerticalBlank(dwFlags, hEvent);

    // Switch to a default presentation interval when an application
    // tries to wait for vertical blank, if we're not already doing so
    if (unlikely(!m_commonIntf->GetWaitForVBlank())) {
      Logger::info("DDraw2Interface::WaitForVerticalBlank: Switching to D3DPRESENT_INTERVAL_DEFAULT for presentation");
      IDxvkLegacyD3DDeviceBridge* deviceBridge = commonD3DDevice->GetD3D9DeviceBridge();
      deviceBridge->UpdatePresentInterval(D3DPRESENT_INTERVAL_DEFAULT);
      m_commonIntf->SetWaitForVBlank(true);
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw2Interface::GetAvailableVidMem(LPDDSCAPS lpDDCaps, LPDWORD lpdwTotal, LPDWORD lpdwFree) {
    if (unlikely(lpdwTotal == nullptr && lpdwFree == nullptr))
      return DD_OK;

    const D3DOptions* d3dOptions = m_commonIntf->GetOptions();

    static constexpr DWORD Megabytes = 1024 * 1024;
    static constexpr DWORD MaxMemory = ddrawCaps::MaxTextureMemory * Megabytes;
    static constexpr DWORD ReservedMemory = ddrawCaps::ReservedTextureMemory * Megabytes;

    D3DCommonDevice* commonD3DDevice = m_commonIntf->GetCommonD3DDevice();
    if (likely(commonD3DDevice != nullptr)) {
      d3d9::IDirect3DDevice9* d3d9Device = commonD3DDevice->GetD3D9Device();

      DWORD total9 = static_cast<DWORD>(commonD3DDevice->GetTotalTextureMemory());
      DWORD free9  = static_cast<DWORD>(d3d9Device->GetAvailableTextureMem());

      if (likely(total9 >= MaxMemory)) {
        const DWORD delta = total9 - MaxMemory;
        total9 = MaxMemory - ReservedMemory;
        free9 = free9 > delta + ReservedMemory ? free9 - (delta + ReservedMemory) : 0u;
      }

      //Logger::debug(str::format("DDraw2Interface::GetAvailableVidMem: Total: ", total9));
      //Logger::debug(str::format("DDraw2Interface::GetAvailableVidMem: Free : ", free9));

      if (lpdwTotal != nullptr)
        *lpdwTotal = total9;
      if (lpdwFree != nullptr)
        *lpdwFree  = d3dOptions->reportFreeTextureMemory ? free9 : 0u;

    } else {
      DWORD total5 = 0u;
      DWORD free5  = 0u;

      HRESULT hr = m_proxy->GetAvailableVidMem(lpDDCaps, &total5, &free5);
      if (unlikely(FAILED(hr))) {
        Logger::err("DDraw2Interface::GetAvailableVidMem: Failed proxied call");
        if (lpdwTotal != nullptr)
          *lpdwTotal = 0u;
        if (lpdwFree != nullptr)
          *lpdwFree  = 0u;
        return hr;
      }

      //Logger::debug(str::format("DDraw2Interface::GetAvailableVidMem: DDraw Total: ", total5));
      //Logger::debug(str::format("DDraw2Interface::GetAvailableVidMem: DDraw Free : ", free5));

      DWORD total9 = 0u;
      DWORD free9  = 0u;

      if (unlikely(total5 < MaxMemory)) {
        total9 = total5;
        free9 = free5;
      } else {
        const DWORD delta = total5 - MaxMemory;
        total9 = MaxMemory - ReservedMemory;
        free9 = free5 > delta + ReservedMemory ? free5 - (delta + ReservedMemory) : 0u;
      }

      //Logger::debug(str::format("DDraw2Interface::GetAvailableVidMem: Total: ", total9));
      //Logger::debug(str::format("DDraw2Interface::GetAvailableVidMem: Free : ", free9));

      if (lpdwTotal != nullptr)
        *lpdwTotal = total9;
      if (lpdwFree != nullptr)
        *lpdwFree  = d3dOptions->reportFreeTextureMemory ? free9 : 0u;
    }

    return DD_OK;
  }

}
