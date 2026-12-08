#include "ddraw_common_interface.h"

#include "d3d_common_device.h"
#include "d3d_common_texture.h"

#include "ddraw/ddraw_surface.h"
#include "ddraw4/ddraw4_surface.h"

#include "d3d3/d3d3_interface.h"

namespace dxvk {

  DWORD DDrawCommonInterface::s_displayModeBitDepth     = 0u;
  DWORD DDrawCommonInterface::s_prevDisplayModeBitDepth = 0u;

  DDrawCommonInterface::DDrawCommonInterface(
        Com<d3d9::IDirect3D9>&& d3d9Intf,
        IDxvkLegacyD3DInterfaceBridge* intfBridge)
    : m_d3dOptions ( D3DOptions(*intfBridge->GetConfig()) )
    , m_d3d9Intf   ( std::move(d3d9Intf) ) {
    if (unlikely(!s_displayModeBitDepth)) {
      d3d9::D3DDISPLAYMODE displayMode9;
      HRESULT hr = m_d3d9Intf->GetAdapterDisplayMode(0, &displayMode9);
      if (unlikely(FAILED(hr)))
        Logger::warn("DDrawCommonInterface: Failed to retrieve initial D3D9 adapter display mode");

      // It's expected this will be 32-bit initially, but determine it based on actual reporting
      const DDPIXELFORMAT modePixelFormat = GetPixelFormatForD3D9AdapterFormat(displayMode9.Format);
      DDrawCommonInterface::s_displayModeBitDepth = modePixelFormat.dwRGBBitCount;
      DDrawCommonInterface::s_prevDisplayModeBitDepth = modePixelFormat.dwRGBBitCount;
    }
  }

  DDrawCommonInterface::~DDrawCommonInterface() {
  }

  HRESULT STDMETHODCALLTYPE DDrawCommonInterface::QueryInterface(REFIID riid, void** ppvObject) {
    *ppvObject = ref(this);
    return S_OK;
  }

  D3D3Interface* DDrawCommonInterface::GetOrCreateD3D3Interface() {
    if (likely(m_d3d3Intf != nullptr))
      return m_d3d3Intf;

    // In case a D3D3 interface doesn't exist, query one from the
    // base DDraw interface, where it will also be cached
    if (likely(m_intf != nullptr)) {
      HRESULT hr = m_intf->QueryInterface(__uuidof(IDirect3D), reinterpret_cast<void**>(&m_d3d3Intf));
      if (unlikely(FAILED(hr)))
        return nullptr;
      // The call to QueryInterface has incremented the public ref
      m_d3d3Intf->Release();

      return m_d3d3Intf;
    }

    return nullptr;
  }

}
