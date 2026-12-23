#include "ddraw7_surface.h"

#include "../d3d_common_device.h"

#include "../ddraw_gamma.h"
#include "../ddraw/ddraw_surface.h"
#include "../ddraw2/ddraw2_surface.h"
#include "../ddraw2/ddraw3_surface.h"
#include "../ddraw4/ddraw4_surface.h"

namespace dxvk {

  DDraw7Surface::DDraw7Surface(
        DDrawCommonSurface* commonSurf,
        Com<IDirectDrawSurface7>&& surfProxy,
        DDraw7Interface* pParent,
        DDraw7Surface* pParentSurf,
        bool isChildObject)
    : DDrawWrappedObject<DDraw7Interface, IDirectDrawSurface7>(pParent, std::move(surfProxy))
    , m_isChildObject ( isChildObject )
    , m_commonSurf ( commonSurf )
    , m_parentSurf ( pParentSurf ) {
    if (m_parent != nullptr) {
      m_commonIntf = m_parent->GetCommonInterface();
    } else if (m_parentSurf != nullptr) {
      m_commonIntf = m_parentSurf->GetCommonInterface();
    } else if (m_commonSurf != nullptr) {
      m_commonIntf = m_commonSurf->GetCommonInterface();
    } else {
      throw DxvkError("DDraw7Surface: ERROR! Failed to retrieve the common interface!");
    }

    if (m_commonSurf == nullptr) {
      m_commonSurf = new DDrawCommonSurface(m_commonIntf);

      // Retrieve and cache the proxy surface desc
      DDSURFACEDESC2 desc;
      desc.dwSize = sizeof(DDSURFACEDESC2);
      m_proxied->GetSurfaceDesc(&desc);

      m_commonSurf->SetDesc(desc);
    }

    // Retrieve and cache the next surface in a flippable chain
    if (unlikely(m_commonSurf->IsFlippable() && !m_commonSurf->IsBackBuffer())) {
      IDirectDrawSurface7* nextFlippable = nullptr;
      EnumAttachedSurfaces(&nextFlippable, ListBackBufferSurfaces7Callback);
      m_nextFlippable = reinterpret_cast<DDraw7Surface*>(nextFlippable);
      if (likely(m_nextFlippable != nullptr)) {
        // The call to EnumAttachedSurfaces has incremented the public ref
        m_nextFlippable->Release();
        //Logger::debug("DDraw7Surface: Retrieved the next swapchain surface");
      }
    }

    DDraw7Interface* ddraw7Intf = m_commonIntf->GetDD7Interface();
    // Create an offscreen plain shadow surface in system memory, if needed
    if (unlikely(m_commonSurf->IsPrimarySurface() &&
                 m_commonIntf->GetOptions()->forceLegacyPresent &&
                 ddraw7Intf != nullptr &&
                !m_commonSurf->IsPalettedFormat())) {
      const DDSURFACEDESC2* surfaceDesc = m_commonSurf->GetDesc();

      DDSURFACEDESC2 shadowDesc = { };
      shadowDesc.dwSize = sizeof(DDSURFACEDESC2);
      shadowDesc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
      shadowDesc.dwWidth = surfaceDesc->dwWidth;
      shadowDesc.dwHeight = surfaceDesc->dwHeight;
      shadowDesc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE;

      // Creating the shadow surface in system memory speeds up our own uploads/downloads,
      // however it might cause stuttering or regress performance if WineD3D performs
      // optimized GPU-to-GPU blitting on the primary surface, e.g. Star Trek: Armada
      if (likely(m_commonIntf->GetOptions()->systemMemoryShadow))
        shadowDesc.ddsCaps.dwCaps |= DDSCAPS_SYSTEMMEMORY;

      Com<IDirectDrawSurface7> ddraw7SurfaceShadow;
      HRESULT hr = ddraw7Intf->GetProxied()->CreateSurface(&shadowDesc, &ddraw7SurfaceShadow, NULL);
      if (unlikely(FAILED(hr))) {
        Logger::warn("DDraw7Surface: Failed to create shadow surface");
      } else {
        DDrawCommonSurface* commonShadowSurf = m_commonSurf->GetCommonShadowSurface();
        m_shadowSurf = new DDraw7Surface(commonShadowSurf, std::move(ddraw7SurfaceShadow),
                                         ddraw7Intf, nullptr, false);
        if (commonShadowSurf == nullptr)
          m_commonSurf->SetCommonShadowSurface(m_shadowSurf->GetCommonSurface());
      }
    }

    DDrawCommonSurface::AddWrappedSurface(this);

    m_commonSurf->SetDD7Surface(this);

    if (m_parentSurf != nullptr
     && m_parentSurf->GetCommonSurface()->IsBackBufferOrFlippable()) {
      const uint32_t index = m_parentSurf->GetCommonSurface()->GetBackBufferIndex();
      m_commonSurf->IncrementBackBufferIndex(index);
    }

    if (m_parent != nullptr && m_isChildObject)
      m_parent->AddRef();

    // Cube texture face surfaces
    m_cubeTexSurfaces.fill(nullptr);

    //Logger::debug(str::format("DDraw7Surface: Created a new surface nr. [[7-", std::hex, this, "]]"));

    if (m_commonSurf->GetOrigin() == nullptr) {
      m_commonSurf->SetOrigin(this);
      m_commonSurf->SetIsAttached(m_parentSurf != nullptr);
      //m_commonSurf->ListSurfaceDetails();
    }
  }

  DDraw7Surface::~DDraw7Surface() {
    if (m_commonSurf->GetOrigin() == this)
      m_commonSurf->SetOrigin(nullptr);

    // Clear the cached depth stencil on the parent if matched
    if (unlikely(m_parentSurf != nullptr && m_commonSurf->IsDepthStencil()
      && m_parentSurf->GetAttachedDepthStencil() == this)) {
      m_parentSurf->SetAttachedDepthStencil(nullptr);
    }

    DDrawCommonSurface::RemoveWrappedSurface(this);

    if (m_depthStencil != nullptr)
      m_depthStencil->SetParentSurface(nullptr);

    // Release all public references on all attached surfaces
    for (auto& attachedSurface : m_attachedSurfaces) {
      attachedSurface.second->SetParentSurface(nullptr);
      uint32_t attachedRef = 0u;
      do {
        attachedRef = attachedSurface.second->Release();
      } while (attachedRef > 0);
    }

    if (m_parent != nullptr && m_isChildObject)
      m_parent->Release();

    m_commonSurf->SetDD7Surface(nullptr);

    //Logger::debug(str::format("DDraw7Surface: Surface nr. [[7-", std::hex, this, "]] bites the dust"));
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::QueryInterface(REFIID riid, void** ppvObject) {
    if (unlikely(ppvObject == nullptr))
      return E_POINTER;

    InitReturnPtr(ppvObject);

    // Shouldn't ever be called in practice
    if (unlikely(riid == __uuidof(IDirect3DTexture))) {
      return E_NOINTERFACE;
    }
    // Black & White queries for IDirect3DTexture2 for whatever reason...
    if (unlikely(riid == __uuidof(IDirect3DTexture2))) {
      return E_NOINTERFACE;
    }
    // Wrap IDirectDrawGammaControl, to potentially ignore application set gamma ramps
    if (riid == __uuidof(IDirectDrawGammaControl)) {
      void* gammaControlProxiedVoid = nullptr;
      // This can never reasonably fail
      m_proxied->QueryInterface(__uuidof(IDirectDrawGammaControl), &gammaControlProxiedVoid);
      Com<IDirectDrawGammaControl> gammaControlProxied = static_cast<IDirectDrawGammaControl*>(gammaControlProxiedVoid);
      *ppvObject = ref(new DDrawGammaControl(m_commonSurf.ptr(), std::move(gammaControlProxied), this));
      return S_OK;
    }
    if (unlikely(riid == __uuidof(IDirectDrawColorControl))) {
      return E_NOINTERFACE;
    }
    // Some games query for legacy ddraw surfaces
    if (riid == __uuidof(IUnknown)
     || riid == __uuidof(IDirectDrawSurface)) {
      if (m_commonSurf->GetDDSurface() != nullptr)
        return m_commonSurf->GetDDSurface()->QueryInterface(riid, ppvObject);

      Com<IDirectDrawSurface> ppvProxyObject;
      HRESULT hr = m_proxied->QueryInterface(riid, reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        return hr;

      try {
        *ppvObject = ref(new DDrawSurface(m_commonSurf.ptr(), std::move(ppvProxyObject),
                                          m_commonIntf->GetDDInterface(), nullptr, false));
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return E_NOINTERFACE;
      }

      return S_OK;
    }
    if (unlikely(riid == __uuidof(IDirectDrawSurface2))) {
      if (m_commonSurf->GetDD2Surface() != nullptr)
        return m_commonSurf->GetDD2Surface()->QueryInterface(riid, ppvObject);

      Com<IDirectDrawSurface2> ppvProxyObject;
      HRESULT hr = m_proxied->QueryInterface(riid, reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        return hr;

      try {
        *ppvObject = ref(new DDraw2Surface(m_commonSurf.ptr(), std::move(ppvProxyObject),
                                           m_commonSurf->GetDDSurface(), nullptr));
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return E_NOINTERFACE;
      }

      return S_OK;
    }
    if (unlikely(riid == __uuidof(IDirectDrawSurface3))) {
      if (m_commonSurf->GetDD3Surface() != nullptr)
        return m_commonSurf->GetDD3Surface()->QueryInterface(riid, ppvObject);

      Com<IDirectDrawSurface3> ppvProxyObject;
      HRESULT hr = m_proxied->QueryInterface(riid, reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        return hr;

      try {
        *ppvObject = ref(new DDraw3Surface(m_commonSurf.ptr(), std::move(ppvProxyObject),
                                           m_commonSurf->GetDDSurface(), nullptr));
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return E_NOINTERFACE;
      }

      return S_OK;
    }
    if (unlikely(riid == __uuidof(IDirectDrawSurface4))) {
      if (m_commonSurf->GetDD4Surface() != nullptr)
        return m_commonSurf->GetDD4Surface()->QueryInterface(riid, ppvObject);

      Com<IDirectDrawSurface4> ppvProxyObject;
      HRESULT hr = m_proxied->QueryInterface(riid, reinterpret_cast<void**>(&ppvProxyObject));
      if (unlikely(FAILED(hr)))
        return hr;

      try {
        *ppvObject = ref(new DDraw4Surface(m_commonSurf.ptr(), std::move(ppvProxyObject),
                                           m_commonIntf->GetDD4Interface(), nullptr, false));
      } catch (const DxvkError& e) {
        Logger::err(e.message());
        return E_NOINTERFACE;
      }

      return S_OK;
    }

    if (likely(riid == __uuidof(IDirectDrawSurface7))) {
      *ppvObject = ref(this);
      return S_OK;
    }

    Logger::warn("DDraw7Surface::QueryInterface: Unknown interface query");
    Logger::warn(str::format(riid));
    return E_NOINTERFACE;
  }

  // On IDirectDrawSurface7, this call will only attach DDSCAPS_ZBUFFER
  // type surfaces and will fail if called with any other surface type.
  HRESULT STDMETHODCALLTYPE DDraw7Surface::AddAttachedSurface(LPDIRECTDRAWSURFACE7 lpDDSAttachedSurface) {
    if (unlikely(lpDDSAttachedSurface == nullptr))
      return DDERR_INVALIDPARAMS;

    if (unlikely(!DDrawCommonSurface::IsWrappedSurface(lpDDSAttachedSurface))) {
      Logger::err("DDraw7Surface::AddAttachedSurface: Received an unwrapped surface");
      return DDERR_CANNOTATTACHSURFACE;
    }

    DDraw7Surface* attachedSurf = static_cast<DDraw7Surface*>(lpDDSAttachedSurface);

    HRESULT hr = m_proxied->AddAttachedSurface(attachedSurf->GetProxied());
    if (unlikely(FAILED(hr)))
      return hr;

    attachedSurf->SetParentSurface(this);
    m_depthStencil = attachedSurf;

    return DD_OK;
  }

  // Docs: "The IDirectDrawSurface7::AddOverlayDirtyRect method is not currently implemented."
  HRESULT STDMETHODCALLTYPE DDraw7Surface::AddOverlayDirtyRect(LPRECT lpRect) {
    return DDERR_UNSUPPORTED;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::Blt(LPRECT lpDestRect, LPDIRECTDRAWSURFACE7 lpDDSrcSurface, LPRECT lpSrcRect, DWORD dwFlags, LPDDBLTFX lpDDBltFx) {
    if (unlikely(lpDDSrcSurface != nullptr
             && !DDrawCommonSurface::IsWrappedSurface(lpDDSrcSurface))) {
      Logger::err("DDraw7Surface::Blt: Received an unwrapped source surface");
      return DDERR_UNSUPPORTED;
    }

    DDraw7Surface* sourceSurface = static_cast<DDraw7Surface*>(lpDDSrcSurface);

    // Write back any dirty surface data from bound D3D9 back buffers or
    // depth stencils, for both the source surface and the current surface
    if (likely(sourceSurface != nullptr)) {
      sourceSurface->DownloadSurfaceData();
    }
    // No point in downloading the destination surface if it's going to be overwritten
    if ((lpDDBltFx == nullptr || (dwFlags & DDBLT_COLORFILL) || (dwFlags & DDBLT_DEPTHFILL)) &&
         m_commonSurf->IsFullSurfaceLock(lpDestRect, nullptr)) {
      m_commonSurf->UnDirtyD3D9Surface();
    } else {
      DownloadSurfaceData();
    }

    d3d9::IDirect3DDevice9* d3d9Device = m_commonSurf->GetRefreshedD3D9Device();
    if (likely(d3d9Device != nullptr)) {
      const bool exclusiveMode = m_commonIntf->GetCooperativeLevel() & DDSCL_EXCLUSIVE;

      // Windowed mode presentation path
      if (!exclusiveMode && sourceSurface != nullptr && m_commonSurf->IsPrimarySurface()) {
        if (unlikely(m_commonIntf->GetOptions()->ignoreWindowedPresent)) {
          return m_proxied->Blt(lpDestRect,
                                sourceSurface != nullptr ? sourceSurface->GetProxied() : nullptr,
                                lpSrcRect, dwFlags, lpDDBltFx);
        }

        // TODO: Handle this properly, not by uploading the RT again
        DDraw7Surface* renderTarget = m_commonSurf->GetCommonD3DDevice()->GetCurrentRenderTarget7();

        if (sourceSurface == renderTarget) {
          renderTarget->InitializeOrUploadD3D9();
          d3d9Device->Present(NULL, NULL, NULL, NULL);
          return DD_OK;
        }
      }
    }

    HRESULT hr = GetProxiedOrShadow()->Blt(lpDestRect,
                                           sourceSurface != nullptr ? sourceSurface->GetProxiedOrShadow() : nullptr,
                                           lpSrcRect, dwFlags, lpDDBltFx);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonSurf->DirtyDDrawSurface();

    if (m_shadowSurf != nullptr && d3d9Device != nullptr) {
      const D3DOptions* d3dOptions = m_commonIntf->GetOptions();
      const bool shouldPresent = d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Auto ?
                                !m_commonSurf->GetCommonD3DDevice()->IsInScene() :
                                 d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Strict ?
                                 false : true;
      if (shouldPresent) {
        InitializeOrUploadD3D9();
        const RECT* presentRect = m_commonSurf->GetCommonD3DDevice()->GetPresentRect();
        d3d9Device->Present(NULL, presentRect, NULL, NULL);
      }
    }

    return DD_OK;
  }

  // Docs: "The IDirectDrawSurface7::BltBatch method is not currently implemented."
  HRESULT STDMETHODCALLTYPE DDraw7Surface::BltBatch(LPDDBLTBATCH lpDDBltBatch, DWORD dwCount, DWORD dwFlags) {
    return DDERR_UNSUPPORTED;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::BltFast(DWORD dwX, DWORD dwY, LPDIRECTDRAWSURFACE7 lpDDSrcSurface, LPRECT lpSrcRect, DWORD dwTrans) {
    if (unlikely(lpDDSrcSurface != nullptr
             && !DDrawCommonSurface::IsWrappedSurface(lpDDSrcSurface))) {
      Logger::err("DDraw7Surface::BltFast: Received an unwrapped source surface");
      return DDERR_UNSUPPORTED;
    }

    DDraw7Surface* sourceSurface = static_cast<DDraw7Surface*>(lpDDSrcSurface);

    const RECT* sourceFullSurfaceRect = nullptr;
    // Write back any dirty surface data from bound D3D9 back buffers or
    // depth stencils, for both the source surface and the current surface
    if (likely(sourceSurface != nullptr)) {
      sourceSurface->DownloadSurfaceData();
      sourceFullSurfaceRect = sourceSurface->GetCommonSurface()->GetFullSurfaceRect();
    }
    // No point in downloading the destination surface if it's going to be overwritten
    if (dwX == 0 && dwY == 0 && (dwTrans & DDBLTFAST_NOCOLORKEY) &&
        m_commonSurf->IsFullSurfaceLock(lpSrcRect, sourceFullSurfaceRect)) {
      m_commonSurf->UnDirtyD3D9Surface();
    } else {
      DownloadSurfaceData();
    }

    d3d9::IDirect3DDevice9* d3d9Device = m_commonSurf->GetRefreshedD3D9Device();
    if (likely(d3d9Device != nullptr)) {
      const bool exclusiveMode = m_commonIntf->GetCooperativeLevel() & DDSCL_EXCLUSIVE;

      // Windowed mode presentation path
      if (!exclusiveMode && sourceSurface != nullptr && m_commonSurf->IsPrimarySurface()) {
        if (unlikely(m_commonIntf->GetOptions()->ignoreWindowedPresent)) {
          return m_proxied->BltFast(dwX, dwY,
                                    sourceSurface != nullptr ? sourceSurface->GetProxied() : nullptr,
                                    lpSrcRect, dwTrans);
        }

        // TODO: Handle this properly, not by uploading the RT again
        DDraw7Surface* renderTarget = m_commonSurf->GetCommonD3DDevice()->GetCurrentRenderTarget7();

        if (sourceSurface == renderTarget) {
          renderTarget->InitializeOrUploadD3D9();
          d3d9Device->Present(NULL, NULL, NULL, NULL);
          return DD_OK;
        }
      }
    }

    HRESULT hr = GetProxiedOrShadow()->BltFast(dwX, dwY,
                                               sourceSurface != nullptr ? sourceSurface->GetProxiedOrShadow() : nullptr,
                                               lpSrcRect, dwTrans);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonSurf->DirtyDDrawSurface();

    if (m_shadowSurf != nullptr && d3d9Device != nullptr) {
      const D3DOptions* d3dOptions = m_commonIntf->GetOptions();
      const bool shouldPresent = d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Auto ?
                                !m_commonSurf->GetCommonD3DDevice()->IsInScene() :
                                 d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Strict ?
                                 false : true;
      if (shouldPresent) {
        InitializeOrUploadD3D9();
        const RECT* presentRect = m_commonSurf->GetCommonD3DDevice()->GetPresentRect();
        d3d9Device->Present(NULL, presentRect, NULL, NULL);
      }
    }

    return DD_OK;
  }

  // This call will technically only detach DDSCAPS_ZBUFFER type surfaces and will reject anything else.
  HRESULT STDMETHODCALLTYPE DDraw7Surface::DeleteAttachedSurface(DWORD dwFlags, LPDIRECTDRAWSURFACE7 lpDDSAttachedSurface) {
    if (unlikely(lpDDSAttachedSurface != nullptr
             && !DDrawCommonSurface::IsWrappedSurface(lpDDSAttachedSurface))) {
      Logger::err("DDraw7Surface::DeleteAttachedSurface: Received an unwrapped surface");
      return DDERR_UNSUPPORTED;
    }

    DDraw7Surface* attachedSurf = static_cast<DDraw7Surface*>(lpDDSAttachedSurface);

    // If lpDDSAttachedSurface is NULL, then all surfaces are detached
    if (attachedSurf == nullptr) {
      HRESULT hr = m_proxied->DeleteAttachedSurface(dwFlags, nullptr);
      if (unlikely(FAILED(hr)))
        return hr;

      // By alterning the elements of the swapchain, the flags associated with the attached surface may change
      if (m_nextFlippable != nullptr)
        m_nextFlippable->GetCommonSurface()->RefreshSurfaceDescripton(false);

      m_depthStencil  = nullptr;
      m_nextFlippable = nullptr;

      // By alterning the elements of the swapchain, the flags associated with this surface may change
      m_commonSurf->RefreshSurfaceDescripton(false);

      return DD_OK;
    }

    HRESULT hr = m_proxied->DeleteAttachedSurface(dwFlags, attachedSurf->GetProxied());
    if (unlikely(FAILED(hr)))
      return hr;

    attachedSurf->SetParentSurface(nullptr);
    // By alterning the elements of the swapchain, the flags associated with the attached surface may change
    attachedSurf->GetCommonSurface()->RefreshSurfaceDescripton(false);

    if (likely(m_depthStencil == attachedSurf)) {
      m_depthStencil = nullptr;
    // Clear the next flippable surface or flippable surface detachment
    } else if (unlikely(m_nextFlippable == attachedSurf)) {
      m_nextFlippable = nullptr;
    }

    // By alterning the elements of the swapchain, the flags associated with this surface may change
    m_commonSurf->RefreshSurfaceDescripton(false);

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::EnumAttachedSurfaces(LPVOID lpContext, LPDDENUMSURFACESCALLBACK7 lpEnumSurfacesCallback) {
    if (unlikely(lpEnumSurfacesCallback == nullptr))
      return DDERR_INVALIDPARAMS;

    std::vector<AttachedSurface7> attachedSurfaces;
    // Enumerate all attached surfaces from the underlying DDraw implementation
    HRESULT hr = m_proxied->EnumAttachedSurfaces(reinterpret_cast<void*>(&attachedSurfaces), EnumAttachedSurfaces7Callback);
    if (unlikely(FAILED(hr)))
      return hr;

    hr = DDENUMRET_OK;

    // Wrap surfaces as needed and perform the actual callback the application is requesting
    for (auto& attachedSurface : attachedSurfaces) {
      if (likely(hr == DDENUMRET_OK)) {
        try {
          auto attachedSurfaceIter = m_attachedSurfaces.find(attachedSurface.surface7);
          if (unlikely(attachedSurfaceIter == m_attachedSurfaces.end())) {
            // Return the already attached depth surface if it exists
            if (unlikely(m_depthStencil != nullptr && attachedSurface.surface7 == m_depthStencil->GetProxied())) {
              hr = lpEnumSurfacesCallback(m_depthStencil.ref(), &attachedSurface.desc, lpContext);
            } else {
              Com<IDirectDrawSurface7> surface7 = attachedSurface.surface7;
              Com<DDraw7Surface> ddraw7Surface = new DDraw7Surface(nullptr, std::move(surface7),
                                                                   m_commonIntf->GetDD7Interface(), this, false);
              m_attachedSurfaces.emplace(std::piecewise_construct,
                                         std::forward_as_tuple(ddraw7Surface->GetProxied()),
                                         std::forward_as_tuple(ddraw7Surface.ref()));
              hr = lpEnumSurfacesCallback(ddraw7Surface.ref(), &attachedSurface.desc, lpContext);
            }
          } else {
            hr = lpEnumSurfacesCallback(attachedSurfaceIter->second.ref(), &attachedSurface.desc, lpContext);
          }
        } catch (const DxvkError& e) {
          Logger::err(e.message());
          return DDERR_GENERIC;
        }
      }

      if (likely(attachedSurface.surface7 != nullptr)) {
        // Release the refcount which was added during proxied callback enumeration
        attachedSurface.surface7->Release();
      }
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::EnumOverlayZOrders(DWORD dwFlags, LPVOID lpContext, LPDDENUMSURFACESCALLBACK7 lpfnCallback) {
    return m_proxied->EnumOverlayZOrders(dwFlags, lpContext, lpfnCallback);
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::Flip(LPDIRECTDRAWSURFACE7 lpDDSurfaceTargetOverride, DWORD dwFlags) {
    if (unlikely(lpDDSurfaceTargetOverride != nullptr
             && !DDrawCommonSurface::IsWrappedSurface(lpDDSurfaceTargetOverride))) {
      Logger::err("DDraw7Surface::Flip: Received an unwrapped override surface");
      return DDERR_UNSUPPORTED;
    }

    DDraw7Surface* overrideSurf = static_cast<DDraw7Surface*>(lpDDSurfaceTargetOverride);

    d3d9::IDirect3DDevice9* d3d9Device = m_commonSurf->GetRefreshedD3D9Device();
    // Overlays can have odd video formats which DXVK doesn't support for RT
    // use, so let DDraw present in case the flipped surface is an overlay
    if (likely(d3d9Device != nullptr && !m_commonSurf->IsOverlay())) {
      // Lost surfaces are not flippable
      HRESULT hr = m_proxied->IsLost();
      if (unlikely(FAILED(hr)))
        return hr;

      if (unlikely(!(m_commonSurf->IsFrontBuffer() || m_commonSurf->IsBackBufferOrFlippable())))
        return DDERR_NOTFLIPPABLE;

      const bool exclusiveMode = m_commonIntf->GetCooperativeLevel() & DDSCL_EXCLUSIVE;

      // Non-exclusive mode validations
      if (unlikely(m_commonSurf->IsPrimarySurface() && !exclusiveMode))
        return DDERR_NOEXCLUSIVEMODE;

      // Exclusive mode validations
      if (unlikely(m_commonSurf->IsBackBufferOrFlippable() && exclusiveMode))
        return DDERR_NOTFLIPPABLE;

      if (unlikely(overrideSurf != nullptr && !overrideSurf->GetCommonSurface()->IsBackBufferOrFlippable()))
        return DDERR_NOTFLIPPABLE;

      D3DCommonDevice* commonD3DDevice = m_commonSurf->GetCommonD3DDevice();

      const bool waitsForVBlank         = m_commonIntf->GetWaitForVBlank();
      const bool shouldNotWaitForVBlank = waitsForVBlank && (dwFlags & DDFLIP_NOVSYNC);
      const bool shouldWaitForVBlank    = !waitsForVBlank && IsVSyncFlipFlag(dwFlags);

      if (unlikely(shouldNotWaitForVBlank || shouldWaitForVBlank)) {
        IDxvkLegacyD3DDeviceBridge* deviceBridge = commonD3DDevice->GetD3D9DeviceBridge();
        // If the interface is waiting for VBlank and we get a no VSync flip, switch
        // to doing immediate presents by resetting the swapchain appropriately
        if (shouldNotWaitForVBlank) {
          Logger::info("DDraw7Surface::Flip: Switching to D3DPRESENT_INTERVAL_IMMEDIATE for presentation");
          deviceBridge->UpdatePresentInterval(D3DPRESENT_INTERVAL_IMMEDIATE);
          m_commonIntf->SetWaitForVBlank(false);
        // If the interface is not waiting for VBlank and we stop getting DDFLIP_NOVSYNC
        // flags, reset the swapchain in order to return to VSync presentation using DEFAULT
        } else if (shouldWaitForVBlank) {
          Logger::info("DDraw7Surface::Flip: Switching to D3DPRESENT_INTERVAL_DEFAULT for presentation");
          deviceBridge->UpdatePresentInterval(D3DPRESENT_INTERVAL_DEFAULT);
          m_commonIntf->SetWaitForVBlank(true);
        }
      }

      const D3DOptions* d3dOptions = m_commonIntf->GetOptions();

      // Workaround for The Sims/other games flipping a different
      // swapchain than the one set on the current D3D device
      if (unlikely(d3dOptions->forceRTFlip && m_commonSurf->IsPrimarySurface())) {
        m_nextFlippable = commonD3DDevice->GetCurrentRenderTarget7();
      }

      if (likely(m_nextFlippable != nullptr)) {
        if (d3dOptions->emulateFrontBuffer) {
          InitializeOrUploadD3D9();
          // Workaround for front buffer image retention issues
          if (m_shadowSurf != nullptr && m_nextFlippable->GetCommonSurface()->IsDDrawSurfaceDirty())
            GetProxiedOrShadow()->BltFast(0, 0, m_nextFlippable->GetProxiedOrShadow(), nullptr, DDBLTFAST_NOCOLORKEY);
        }
        m_nextFlippable->InitializeOrUploadD3D9();
      } else {
        InitializeOrUploadD3D9();
      }

      if (unlikely(exclusiveMode && d3dOptions->forceWindowResize))
        commonD3DDevice->GetD3D9DeviceBridge()->UpdateFullScreenWindowSize();

      const RECT* presentRect = commonD3DDevice->GetPresentRect();
      d3d9Device->Present(NULL, presentRect, NULL, NULL);

    } else {
      HRESULT hr = m_proxied->Flip(overrideSurf != nullptr ? overrideSurf->GetProxied() : nullptr, dwFlags);
      if (unlikely(FAILED(hr)))
        return hr;

      // Update the VBlank wait status based on the flip flags
      m_commonIntf->SetWaitForVBlank(IsVSyncFlipFlag(dwFlags));
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetAttachedSurface(LPDDSCAPS2 lpDDSCaps, LPDIRECTDRAWSURFACE7 *lplpDDAttachedSurface) {
    if (unlikely(lpDDSCaps == nullptr || lplpDDAttachedSurface == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpDDAttachedSurface);

    Com<IDirectDrawSurface7> surface;
    HRESULT hr = m_proxied->GetAttachedSurface(lpDDSCaps, &surface);
    // These are rather common, as some games query expecting to get nothing in return, for
    // example it's a common use case to query the mip attach chain until nothing is returned
    if (FAILED(hr))
      return hr;

    try {
      auto attachedSurfaceIter = m_attachedSurfaces.find(surface.ptr());
      if (unlikely(attachedSurfaceIter == m_attachedSurfaces.end())) {
        // Return the already attached depth surface if it exists
        if (unlikely(m_depthStencil != nullptr && surface.ptr() == m_depthStencil->GetProxied())) {
          *lplpDDAttachedSurface = m_depthStencil.ref();
        } else {
          Com<DDraw7Surface> ddraw7Surface = new DDraw7Surface(nullptr, std::move(surface),
                                                               m_commonIntf->GetDD7Interface(), this, false);
          m_attachedSurfaces.emplace(std::piecewise_construct,
                                     std::forward_as_tuple(ddraw7Surface->GetProxied()),
                                     std::forward_as_tuple(ddraw7Surface.ref()));
          *lplpDDAttachedSurface = ddraw7Surface.ref();
        }
      } else {
        *lplpDDAttachedSurface = attachedSurfaceIter->second.ref();
      }
    } catch (const DxvkError& e) {
      Logger::err(e.message());
      return DDERR_GENERIC;
    }

    return DD_OK;
  }

  // Blitting can be done at any time and completes within its call frame
  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetBltStatus(DWORD dwFlags) {
    if (likely(dwFlags == DDGBS_CANBLT || dwFlags == DDGBS_ISBLTDONE))
      return DD_OK;

    return DDERR_INVALIDPARAMS;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetCaps(LPDDSCAPS2 lpDDSCaps) {
    if (unlikely(lpDDSCaps == nullptr))
      return DDERR_INVALIDPARAMS;

    *lpDDSCaps = m_commonSurf->GetDesc()->ddsCaps;

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetClipper(LPDIRECTDRAWCLIPPER *lplpDDClipper) {
    if (unlikely(lplpDDClipper == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpDDClipper);

    DDrawClipper* clipper = m_commonSurf->GetClipper();

    if (unlikely(clipper == nullptr))
      return DDERR_NOCLIPPERATTACHED;

    *lplpDDClipper = ref(clipper);

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetColorKey(DWORD dwFlags, LPDDCOLORKEY lpDDColorKey) {
    return m_proxied->GetColorKey(dwFlags, lpDDColorKey);
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetDC(HDC *lphDC) {
    // Direct D3D9 path which can sometimes be faster (and other times slower)
    if (unlikely(m_commonIntf->GetOptions()->forceDCForwarding && m_commonSurf->IsInitialized())) {
      InitializeOrUploadD3D9();

      HRESULT hr = m_commonSurf->GetD3D9Surface()->GetDC(lphDC);
      if (unlikely(FAILED(hr)))
        return DDERR_INVALIDPARAMS;

      return DD_OK;
    }

    // Write back any dirty surface data from bound D3D9 back buffers or depth stencils
    DownloadSurfaceData();

    return GetProxiedOrShadow()->GetDC(lphDC);
  }

  // Flipping can be done at any time and completes within its call frame
  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetFlipStatus(DWORD dwFlags) {
    if (likely(dwFlags == DDGFS_CANFLIP || dwFlags == DDGFS_ISFLIPDONE))
      return DD_OK;

    return DDERR_INVALIDPARAMS;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetOverlayPosition(LPLONG lplX, LPLONG lplY) {
    return m_proxied->GetOverlayPosition(lplX, lplY);
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetPalette(LPDIRECTDRAWPALETTE *lplpDDPalette) {
    if (unlikely(lplpDDPalette == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpDDPalette);

    DDrawPalette* palette = m_commonSurf->GetPalette();

    if (unlikely(palette == nullptr))
      return DDERR_NOPALETTEATTACHED;

    *lplpDDPalette = ref(palette);

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetPixelFormat(LPDDPIXELFORMAT lpDDPixelFormat) {
    if (unlikely(lpDDPixelFormat == nullptr))
      return DDERR_INVALIDPARAMS;

    *lpDDPixelFormat = m_commonSurf->GetDesc()->ddpfPixelFormat;

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetSurfaceDesc(LPDDSURFACEDESC2 lpDDSurfaceDesc) {
    if (unlikely(lpDDSurfaceDesc == nullptr))
      return DDERR_INVALIDPARAMS;

    if (unlikely(lpDDSurfaceDesc->dwSize != sizeof(DDSURFACEDESC2)))
      return DDERR_INVALIDPARAMS;

    *lpDDSurfaceDesc = *m_commonSurf->GetDesc();

    return DD_OK;
  }

  // According to the docs: "Because the DirectDrawSurface object is initialized
  // when it's created, this method always returns DDERR_ALREADYINITIALIZED."
  HRESULT STDMETHODCALLTYPE DDraw7Surface::Initialize(LPDIRECTDRAW lpDD, LPDDSURFACEDESC2 lpDDSurfaceDesc) {
    return DDERR_ALREADYINITIALIZED;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::IsLost() {
    return m_proxied->IsLost();
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::Lock(LPRECT lpDestRect, LPDDSURFACEDESC2 lpDDSurfaceDesc, DWORD dwFlags, HANDLE hEvent) {
    // Write back any dirty surface data from bound D3D9 back buffers or depth stencils
    DownloadSurfaceData();

    HRESULT hr = GetProxiedOrShadow()->Lock(lpDestRect, lpDDSurfaceDesc, dwFlags, hEvent);
    if (unlikely(FAILED(hr)))
      return hr;

    // For single surface locks, track the READONLY flag in order to skip dirtying
    // on Unlock(). Reset flag tracking in case of multiple simultaneous locks,
    // which are technically possible but extremely rare in practice.
    if (likely(!m_readOnlyLock)) {
      m_readOnlyLock = (dwFlags & DDLOCK_READONLY) && !(dwFlags & DDLOCK_WRITEONLY);
    } else {
      m_readOnlyLock = false;
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::ReleaseDC(HDC hDC) {
    // Direct D3D9 path which can sometimes be faster (and other times slower)
    if (unlikely(m_commonIntf->GetOptions()->forceDCForwarding && m_commonSurf->IsInitialized())) {
      HRESULT hr = m_commonSurf->GetD3D9Surface()->ReleaseDC(hDC);
      if (unlikely(FAILED(hr)))
        return DDERR_INVALIDPARAMS;

      m_commonSurf->DirtyD3D9Surface();

      return DD_OK;
    }

    HRESULT hr = GetProxiedOrShadow()->ReleaseDC(hDC);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonSurf->DirtyDDrawSurface();

    if (m_shadowSurf != nullptr) {
      d3d9::IDirect3DDevice9* d3d9Device = m_commonSurf->GetRefreshedD3D9Device();
      if (likely(d3d9Device != nullptr)) {
        const D3DOptions* d3dOptions = m_commonIntf->GetOptions();
        const bool shouldPresent = d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Auto ?
                                  !m_commonSurf->GetCommonD3DDevice()->IsInScene() :
                                   d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Strict ?
                                   false : true;
        if (shouldPresent) {
          InitializeOrUploadD3D9();
          const RECT* presentRect = m_commonSurf->GetCommonD3DDevice()->GetPresentRect();
          d3d9Device->Present(NULL, presentRect, NULL, NULL);
        }
      }
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::Restore() {
    return m_proxied->Restore();
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetClipper(LPDIRECTDRAWCLIPPER lpDDClipper) {
    DDrawClipper* ddrawClipper = static_cast<DDrawClipper*>(lpDDClipper);

    // A nullptr lpDDClipper gets the current clipper detached
    HRESULT hr = m_proxied->SetClipper(ddrawClipper != nullptr ? ddrawClipper->GetProxied() : nullptr);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonSurf->SetClipper(ddrawClipper);

    if (ddrawClipper != nullptr) {
      // Retrieve a hWnd, if needed, during clipper attachment
      HWND hWnd = nullptr;
      ddrawClipper->GetProxied()->GetHWnd(&hWnd);
      if (hWnd != nullptr)
        m_commonIntf->SetHWND(hWnd);
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetColorKey(DWORD dwFlags, LPDDCOLORKEY lpDDColorKey) {
    // The Combat Mission series of games set a color key which is
    // outside the color range of the surface they are setting it on...
    // clamp it to the surface color depth in that case. This doesn't
    // appear to work well universally, however, so only apply when needed.
    if (unlikely(m_commonIntf->GetOptions()->colorKeyMasking && lpDDColorKey != nullptr)) {
      const uint8_t colorBitCount = m_commonSurf->GetColorBitCount();
      if (likely(colorBitCount < 32u)) {
        lpDDColorKey->dwColorSpaceLowValue  &= (1 << colorBitCount) - 1;
        lpDDColorKey->dwColorSpaceHighValue &= (1 << colorBitCount) - 1;
      }
    }

    HRESULT hr = m_proxied->SetColorKey(dwFlags, lpDDColorKey);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonSurf->RefreshSurfaceDescripton(false);

    // Color keys are used during blits, so make sure the shadow surface is in sync
    if (unlikely(m_shadowSurf != nullptr)) {
      hr = m_shadowSurf->GetProxied()->SetColorKey(dwFlags, lpDDColorKey);
      if (unlikely(FAILED(hr))) {
        Logger::warn("DDraw7Surface::SetColorKey: Failed to set shadow surface color key");
      } else {
        m_shadowSurf->GetCommonSurface()->RefreshSurfaceDescripton(false);
      }
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetOverlayPosition(LONG lX, LONG lY) {
    return m_proxied->SetOverlayPosition(lX, lY);
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetPalette(LPDIRECTDRAWPALETTE lpDDPalette) {
    DownloadSurfaceData();

    DDrawPalette* ddrawPalette = static_cast<DDrawPalette*>(lpDDPalette);

    // A nullptr lpDDPalette gets the current palette detached
    HRESULT hr = GetProxiedOrShadow()->SetPalette(ddrawPalette != nullptr ? ddrawPalette->GetProxied() : nullptr);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonSurf->SetPalette(ddrawPalette);
    m_commonSurf->DirtyDDrawSurface();

    // We don't currently support P8 primary surfaces
    if (unlikely(m_shadowSurf != nullptr)) {
      d3d9::IDirect3DDevice9* d3d9Device = m_commonSurf->GetRefreshedD3D9Device();
      if (likely(d3d9Device != nullptr)) {
        const D3DOptions* d3dOptions = m_commonIntf->GetOptions();
        const bool shouldPresent = d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Auto ?
                                  !m_commonSurf->GetCommonD3DDevice()->IsInScene() :
                                   d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Strict ?
                                   false : true;
        if (shouldPresent) {
          InitializeOrUploadD3D9();
          const RECT* presentRect = m_commonSurf->GetCommonD3DDevice()->GetPresentRect();
          d3d9Device->Present(NULL, presentRect, NULL, NULL);
        }
      }
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::Unlock(LPRECT lpSurfaceData) {
    HRESULT hr = GetProxiedOrShadow()->Unlock(lpSurfaceData);
    if (unlikely(FAILED(hr)))
      return hr;

    if (!m_readOnlyLock) {
      m_commonSurf->DirtyDDrawSurface();

      if (m_shadowSurf != nullptr) {
        d3d9::IDirect3DDevice9* d3d9Device = m_commonSurf->GetRefreshedD3D9Device();
        if (likely(d3d9Device != nullptr)) {
          const D3DOptions* d3dOptions = m_commonIntf->GetOptions();
          const bool shouldPresent = d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Auto ?
                                    !m_commonSurf->GetCommonD3DDevice()->IsInScene() :
                                     d3dOptions->legacyPresentGuard == D3DLegacyPresentGuard::Strict ?
                                     false : true;
          if (shouldPresent) {
            InitializeOrUploadD3D9();
            const RECT* presentRect = m_commonSurf->GetCommonD3DDevice()->GetPresentRect();
            d3d9Device->Present(NULL, presentRect, NULL, NULL);
          }
        }
      }
    } else {
      m_readOnlyLock = false;
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::UpdateOverlay(LPRECT lpSrcRect, LPDIRECTDRAWSURFACE7 lpDDDestSurface, LPRECT lpDestRect, DWORD dwFlags, LPDDOVERLAYFX lpDDOverlayFx) {
    if (unlikely(lpDDDestSurface == nullptr))
      return DDERR_INVALIDPARAMS;

    if (unlikely(!DDrawCommonSurface::IsWrappedSurface(lpDDDestSurface))) {
      Logger::err("DDraw7Surface::UpdateOverlay: Received an unwrapped surface");
      return DDERR_UNSUPPORTED;
    }

    DDraw7Surface* ddraw7Surface = static_cast<DDraw7Surface*>(lpDDDestSurface);
    return m_proxied->UpdateOverlay(lpSrcRect, ddraw7Surface->GetProxied(), lpDestRect, dwFlags, lpDDOverlayFx);
  }

  // Docs: "The IDirectDrawSurface7::UpdateOverlayDisplay method is not currently implemented."
  HRESULT STDMETHODCALLTYPE DDraw7Surface::UpdateOverlayDisplay(DWORD dwFlags) {
    return DDERR_UNSUPPORTED;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::UpdateOverlayZOrder(DWORD dwFlags, LPDIRECTDRAWSURFACE7 lpDDSReference) {
    if (unlikely(lpDDSReference != nullptr
              && !DDrawCommonSurface::IsWrappedSurface(lpDDSReference))) {
      Logger::err("DDraw7Surface::UpdateOverlayZOrder: Received an unwrapped surface");
      return DDERR_UNSUPPORTED;
    }

    if (lpDDSReference == nullptr) {
      return m_proxied->UpdateOverlayZOrder(dwFlags, lpDDSReference);
    } else {
      DDraw7Surface* ddraw7Surface = static_cast<DDraw7Surface*>(lpDDSReference);
      return m_proxied->UpdateOverlayZOrder(dwFlags, ddraw7Surface->GetProxied());
    }
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetDDInterface(LPVOID *lplpDD) {
    if (unlikely(lplpDD == nullptr))
      return DDERR_INVALIDPARAMS;

    InitReturnPtr(lplpDD);

    if (unlikely(m_commonIntf->GetDD7Interface() == nullptr)) {
      Logger::err("DDraw7Surface::GetDDInterface: Found no valid parent interface");
      return DDERR_NOTFOUND;
    }

    *lplpDD = ref(m_commonIntf->GetDD7Interface());

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::PageLock(DWORD dwFlags) {
    return m_proxied->PageLock(dwFlags);
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::PageUnlock(DWORD dwFlags) {
    return m_proxied->PageUnlock(dwFlags);
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetSurfaceDesc(LPDDSURFACEDESC2 lpDDSD, DWORD dwFlags) {
    // Can be used only to set the surface data and pixel format
    // used by an explicit system-memory surface (will be validated)
    HRESULT hr = m_proxied->SetSurfaceDesc(lpDDSD, dwFlags);
    if (unlikely(FAILED(hr)))
      return hr;

    m_commonSurf->RefreshSurfaceDescripton(true);
    // We may need to recreate the d3d9 object based on the new desc
    m_commonSurf->ResetD3D9Objects();

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetPrivateData(REFGUID tag, LPVOID pData, DWORD cbSize, DWORD dwFlags) {
    return m_proxied->SetPrivateData(tag, pData, cbSize, dwFlags);
  }

  // Silent Hunter II needs to get these from the proxy surface, as it
  // sets them otherwise... it doesn't call SetPrivateData at all
  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetPrivateData(REFGUID tag, LPVOID pBuffer, LPDWORD pcbBufferSize) {
    return m_proxied->GetPrivateData(tag, pBuffer, pcbBufferSize);
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::FreePrivateData(REFGUID tag) {
    return m_proxied->FreePrivateData(tag);
  }

  // Docs: "The only defined uniqueness value is 0, indicating that the surface
  // is likely to be changing beyond the control of DirectDraw."
  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetUniquenessValue(LPDWORD pValue) {
    if (unlikely(pValue == nullptr))
      return DDERR_INVALIDPARAMS;

    *pValue = 0;

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::ChangeUniquenessValue() {
    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetPriority(DWORD prio) {
    // Docs: "This method succeeds only on managed textures."
    if (unlikely(!m_commonSurf->IsManaged()))
      return DDERR_INVALIDOBJECT;

    m_commonSurf->SetPriority(prio);

    m_commonSurf->RefreshD3DDevice();
    // Defer setting the priority until we have a D3D9 texture
    if (unlikely(!m_commonSurf->IsInitialized()))
      return DD_OK;

    if (m_commonSurf->GetD3D9Texture() != nullptr) {
      m_commonSurf->GetD3D9Texture()->SetPriority(prio);
    } else if (m_commonSurf->GetD3D9CubeTexture() != nullptr) {
      m_commonSurf->GetD3D9CubeTexture()->SetPriority(prio);
    } else {
      return DDERR_INVALIDOBJECT;
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetPriority(LPDWORD prio) {
    if (unlikely(prio == nullptr))
      return DDERR_INVALIDPARAMS;

    if (unlikely(!m_commonSurf->IsManaged()))
      return DDERR_INVALIDOBJECT;

    *prio = m_commonSurf->GetPriority();

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::SetLOD(DWORD lod) {
    // Docs: "This method succeeds only on managed textures."
    if (unlikely(!m_commonSurf->IsManaged()))
      return DDERR_INVALIDOBJECT;

    m_commonSurf->SetLOD(lod);

    m_commonSurf->RefreshD3DDevice();
    // Defer setting the LOD until we have a D3D9 texture
    if (unlikely(!m_commonSurf->IsInitialized()))
      return DD_OK;

    // Docs: "This method succeeds only on managed textures."
    if (m_commonSurf->GetD3D9Texture() != nullptr) {
      m_commonSurf->GetD3D9Texture()->SetLOD(lod);
    } else if (m_commonSurf->GetD3D9CubeTexture() != nullptr) {
      m_commonSurf->GetD3D9CubeTexture()->SetLOD(lod);
    } else {
      return DDERR_INVALIDOBJECT;
    }

    return DD_OK;
  }

  HRESULT STDMETHODCALLTYPE DDraw7Surface::GetLOD(LPDWORD lod) {
    if (unlikely(lod == nullptr))
      return DDERR_INVALIDPARAMS;

    if (unlikely(!m_commonSurf->IsManaged()))
      return DDERR_INVALIDOBJECT;

    *lod = m_commonSurf->GetLOD();

    return DD_OK;
  }

  HRESULT DDraw7Surface::InitializeD3D9RenderTarget() {
    if (unlikely(m_commonSurf->IsPalettedFormat()))
      return DD_OK;

    m_commonSurf->RefreshD3DDevice();

    if (unlikely(!m_commonSurf->IsInitialized())) {
      HRESULT hr = m_commonSurf->InitializeD3D9(true);
      if (unlikely(FAILED(hr))) {
        Logger::err(str::format("DDraw7Surface::InitializeD3D9RenderTarget: Failed to initialize surface nr. [[7-", std::hex, this, "]]"));
        return hr;
      }

      if (unlikely(m_commonSurf->GetD3D9SurfaceType() == D3D9SurfaceType::CubeTexture))
        InitializeAllCubeMapSurfaces();

      return UploadSurfaceData();
    }

    return DD_OK;
  }

  HRESULT DDraw7Surface::InitializeD3D9DepthStencil() {
    m_commonSurf->RefreshD3DDevice();

    if (unlikely(!m_commonSurf->IsInitialized())) {
      HRESULT hr = m_commonSurf->InitializeD3D9(false);
      if (unlikely(FAILED(hr))) {
        Logger::err(str::format("DDraw7Surface::InitializeD3D9DepthStencil: Failed to initialize surface nr. [[7-", std::hex, this, "]]"));
        return hr;
      }

      return UploadSurfaceData();
    }

    return DD_OK;
  }

  HRESULT DDraw7Surface::InitializeOrUploadD3D9() {
    if (unlikely(m_commonSurf->IsPalettedFormat()))
      return DD_OK;

    d3d9::IDirect3DDevice9* d3d9Device = m_commonSurf->GetRefreshedD3D9Device();

    // Fast skip
    if (unlikely(d3d9Device == nullptr))
      return DD_OK;

    if (unlikely(!m_commonSurf->IsInitialized())) {
      const bool initRenderTarget = m_commonSurf->GetCommonD3DDevice()->IsCurrentRenderTarget(m_commonSurf.ptr());

      HRESULT hr = m_commonSurf->InitializeD3D9(initRenderTarget);
      if (unlikely(FAILED(hr))) {
        Logger::err(str::format("DDraw7Surface::InitializeOrUploadD3D9: Failed to initialize surface nr. [[7-", std::hex, this, "]]"));
        return hr;
      }

      if (unlikely(m_commonSurf->GetD3D9SurfaceType() == D3D9SurfaceType::CubeTexture))
        InitializeAllCubeMapSurfaces();
    }

    return UploadSurfaceData();
  }

  void DDraw7Surface::DownloadSurfaceData() {
    // Some games, like The Settlers IV, use multiple devices for rendering, one to handle
    // terrain and the overall 3D scene, and one to create textures/sprites to overlay on
    // top of it. Since DXVK's D3D9 backend does not restrict cross-device surface/texture
    // use, simply skip changing assigned surface devices during downloads. This is essentially
    // a hack, which by some miracle works well enough in some cases, though may explode in others.
    if (likely(!m_commonIntf->GetOptions()->deviceResourceSharing))
      m_commonSurf->RefreshD3DDevice();

    // TODO: We are technically ignoring mip maps as is, though that will probably never be an issue
    if (m_commonSurf->IsD3D9SurfaceDirty() && m_commonSurf->IsInitialized()) {
      //Logger::debug(str::format("DDraw7Surface::DownloadSurfaceData: Downloading nr. [[7-", std::hex, this, "]]"));
      BlitToDDrawSurface<IDirectDrawSurface7, DDSURFACEDESC2>(GetProxiedOrShadow(), m_commonSurf->GetD3D9Surface(),
                                                              m_commonSurf->IsDXTFormat());
      m_commonSurf->UnDirtyD3D9Surface();
    }
  }

  inline void DDraw7Surface::InitializeAndAttachCubeFace(
        IDirectDrawSurface7* surface,
        d3d9::IDirect3DCubeTexture9* cubeTex9) {
    Com<DDraw7Surface> face7;

    Com<IDirectDrawSurface7> faceProxied = surface;
    // Release the refcount which was added during proxied callback enumeration
    surface->Release();
    try {
      face7 = new DDraw7Surface(nullptr, std::move(faceProxied),
                                m_commonIntf->GetDD7Interface(), this, false);
    } catch (const DxvkError& e) {
      Logger::err(e.message());
      Logger::err("InitializeAndAttachCubeFace: Failed to create wrapped cube face surface");
    }

    if (likely(face7 != nullptr)) {
      DDSURFACEDESC2 desc;
      desc.dwSize = sizeof(DDSURFACEDESC2);
      surface->GetSurfaceDesc(&desc);
      const d3d9::D3DCUBEMAP_FACES face = GetCubemapFace(&desc);

      Com<d3d9::IDirect3DSurface9> face9;
      cubeTex9->GetCubeMapSurface(face, 0, &face9);
      face7->GetCommonSurface()->SetD3D9Surface(std::move(face9));
      m_attachedSurfaces.emplace(std::piecewise_construct,
                                 std::forward_as_tuple(face7->GetProxied()),
                                 std::forward_as_tuple(face7.ref()));
    }
  }

  inline void DDraw7Surface::InitializeAllCubeMapSurfaces() {
    CubeMapAttachedSurfaces cubeMapAttachedSurfaces;
    m_proxied->EnumAttachedSurfaces(&cubeMapAttachedSurfaces, EnumAndAttachCubeMapFacesCallback);

    // The positive X surfaces is this surface, so nothing should be retrieved
    if (unlikely(cubeMapAttachedSurfaces.positiveX != nullptr))
      Logger::warn("DDraw7Surface::InitializeAllCubeMapSurfaces: Non-null positive X cube map face");

    m_cubeTexSurfaces[0] = m_proxied.ptr();

    d3d9::IDirect3DCubeTexture9* cubeTex9 = m_commonSurf->GetD3D9CubeTexture();
    // We can't know in advance which faces have been generated,
    // so check them one by one, initialize and bind as needed
    if (likely(cubeMapAttachedSurfaces.negativeX != nullptr)) {
      m_cubeTexSurfaces[1] = cubeMapAttachedSurfaces.negativeX;
      InitializeAndAttachCubeFace(cubeMapAttachedSurfaces.negativeX, cubeTex9);
    }
    if (likely(cubeMapAttachedSurfaces.positiveY != nullptr)) {
      m_cubeTexSurfaces[2] = cubeMapAttachedSurfaces.positiveY;
      InitializeAndAttachCubeFace(cubeMapAttachedSurfaces.positiveY, cubeTex9);
    }
    if (likely(cubeMapAttachedSurfaces.negativeY != nullptr)) {
      m_cubeTexSurfaces[3] = cubeMapAttachedSurfaces.negativeY;
      InitializeAndAttachCubeFace(cubeMapAttachedSurfaces.negativeY, cubeTex9);
    }
    if (likely(cubeMapAttachedSurfaces.positiveZ != nullptr)) {
      m_cubeTexSurfaces[4] = cubeMapAttachedSurfaces.positiveZ;
      InitializeAndAttachCubeFace(cubeMapAttachedSurfaces.positiveZ, cubeTex9);
    }
    if (likely(cubeMapAttachedSurfaces.negativeZ != nullptr)) {
      m_cubeTexSurfaces[5] = cubeMapAttachedSurfaces.negativeZ;
      InitializeAndAttachCubeFace(cubeMapAttachedSurfaces.negativeZ, cubeTex9);
    }
  }

  inline HRESULT DDraw7Surface::UploadSurfaceData() {
    //Fast skip
    if (!m_commonSurf->IsDDrawSurfaceDirty())
      return DD_OK;

    //Logger::debug(str::format("DDraw7Surface::UploadSurfaceData: Uploading nr. [[7-", std::hex, this, "]]"));

    const D3D9SurfaceType surfaceType9 = m_commonSurf->GetD3D9SurfaceType();

    switch (surfaceType9) {
      case D3D9SurfaceType::CubeTexture: {
        // In theory we won't know which faces have been generated,
        // so check them one by one, and upload as needed
        const uint32_t mipCount    = m_commonSurf->GetMipCount();
        const bool     isDXTFormat = m_commonSurf->IsDXTFormat();

        d3d9::IDirect3DCubeTexture9* cubeTex9 = m_commonSurf->GetD3D9CubeTexture();

        for (auto& cubeTexSurface : m_cubeTexSurfaces) {
          if (likely(cubeTexSurface != nullptr)) {
            BlitToD3D9CubeTexture<IDirectDrawSurface7, DDSURFACEDESC2>(cubeTex9, cubeTexSurface,
                                                                       mipCount, isDXTFormat);
          }
        }

        break;
      }
      case D3D9SurfaceType::Texture:
        BlitToD3D9Texture<IDirectDrawSurface7, DDSURFACEDESC2>(m_commonSurf->GetD3D9Texture(), m_proxied.ptr(),
                                                               m_commonSurf->GetMipCount(), m_commonSurf->IsDXTFormat());
        break;
      default:
        BlitToD3D9Surface<IDirectDrawSurface7, DDSURFACEDESC2>(m_commonSurf->GetD3D9Surface(), GetProxiedOrShadow(),
                                                               m_commonSurf->IsDXTFormat());
        break;
    }

    m_commonSurf->UnDirtyDDrawSurface();

    return DD_OK;
  }

}
