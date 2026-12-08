#include "d3d_common_texture.h"

#include "ddraw_common_interface.h"

namespace dxvk {

  std::atomic<D3DTEXTUREHANDLE> D3DCommonTexture::s_textureHandle = { 0u };

  D3DCommonTexture::D3DCommonTexture(DDrawCommonSurface* commonSurf)
    : m_commonSurf ( commonSurf ) {
  }

  D3DCommonTexture::~D3DCommonTexture() {
    if (m_textureHandle)
      D3DCommonTexture::ReleaseTextureHandle(m_textureHandle);
  }

  HRESULT STDMETHODCALLTYPE D3DCommonTexture::QueryInterface(REFIID riid, void** ppvObject) {
    *ppvObject = ref(this);
    return S_OK;
  }

  HRESULT D3DCommonTexture::GetHandleCommon(LPD3DTEXTUREHANDLE lpHandle) {
    if (unlikely(!m_commonSurf->IsTexture())) {
      // The Sims tries to get a handle from a surface which wasn't created with the DDSCAPS_TEXTURE
      // flag, so manually flag it as a texture before we initialize its D3D9 object
      if (likely(!m_commonSurf->IsInitialized())) {
        m_commonSurf->MarkWithTextureHandle();
      // If for some reason this happens after it's initialized, there's nothing we can do but log an error
      } else {
        Logger::err("D3DCommonTexture::GetHandleCommon: Parent surface isn't a texture");
      }
    }

    if (!m_textureHandle) {
      m_textureHandle = ++s_textureHandle;
      D3DCommonTexture::EmplaceTexture(m_textureHandle, this);
    }

    *lpHandle = m_textureHandle;

    return D3D_OK;
  }

  D3DCommonTexture* D3DCommonTexture::GetCommonTextureFromHandle(D3DTEXTUREHANDLE handle) {
    if (unlikely(handle == 0))
      return nullptr;

    auto texturesIter = s_textures.find(handle);
    if (unlikely(texturesIter == s_textures.end())) {
      Logger::warn(str::format("D3DCommonTexture::GetCommonTextureFromHandle: Invalid handle: ", handle));
      return nullptr;
    }

    return texturesIter->second;
  }

  void D3DCommonTexture::EmplaceTexture(D3DTEXTUREHANDLE handle, D3DCommonTexture* commonTex) {
    s_textures.emplace(std::piecewise_construct,
                       std::forward_as_tuple(handle),
                       std::forward_as_tuple(commonTex));
  }

  void D3DCommonTexture::ReleaseTextureHandle(D3DTEXTUREHANDLE handle) {
    auto textureIter = s_textures.find(handle);

    if (likely(textureIter != s_textures.end()))
      s_textures.erase(textureIter);
  }

}
