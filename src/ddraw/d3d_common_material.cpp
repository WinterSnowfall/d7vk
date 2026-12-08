#include "d3d_common_material.h"

#include "d3d_common_device.h"

namespace dxvk {

  std::atomic<D3DMATERIALHANDLE> D3DCommonMaterial::s_materialHandle = { 0u };

  D3DCommonMaterial::D3DCommonMaterial() {
  }

  D3DCommonMaterial::~D3DCommonMaterial() {
    if (m_materialHandle)
      D3DCommonMaterial::ReleaseMaterialHandle(m_materialHandle);
  }

  HRESULT STDMETHODCALLTYPE D3DCommonMaterial::QueryInterface(REFIID riid, void** ppvObject) {
    *ppvObject = ref(this);
    return S_OK;
  }

  HRESULT D3DCommonMaterial::SetMaterialCommon(D3DMATERIAL* data, D3DCommonDevice* commonD3DDevice) {
    m_material9.Diffuse  = data->dcvDiffuse;
    m_material9.Ambient  = data->dcvAmbient;
    m_material9.Specular = data->dcvSpecular;
    m_material9.Emissive = data->dcvEmissive;
    m_material9.Power    = data->dvPower;

    m_dirtyColor = true;

    // Update the D3D9 material directly if it's actively being used
    if (m_materialHandle && commonD3DDevice != nullptr) {
      const D3DMATERIALHANDLE currentHandle = commonD3DDevice->GetCurrentMaterialHandle();
      if (currentHandle == m_materialHandle)
        commonD3DDevice->GetD3D9Device()->SetMaterial(&m_material9);
    }

    return D3D_OK;
  }

  HRESULT D3DCommonMaterial::GetMaterialCommon(D3DMATERIAL* data) {
    data->dcvDiffuse  = m_material9.Diffuse;
    data->dcvAmbient  = m_material9.Ambient;
    data->dcvSpecular = m_material9.Specular;
    data->dcvEmissive = m_material9.Emissive;
    data->dvPower     = m_material9.Power;
    data->hTexture    = 0u; // Relevant only for IID_IDirect3DRampDevice
    data->dwRampSize  = 0u; // Relevant only for IID_IDirect3DRampDevice

    return D3D_OK;
  }

  HRESULT D3DCommonMaterial::GetHandleCommon(D3DMATERIALHANDLE* handle) {
    if (!m_materialHandle) {
      m_materialHandle = ++s_materialHandle;
      D3DCommonMaterial::EmplaceMaterial(m_materialHandle, this);
    }

    *handle = m_materialHandle;

    return D3D_OK;
  }

  D3DCommonMaterial* D3DCommonMaterial::GetCommonMaterialFromHandle(D3DMATERIALHANDLE handle) {
    if (unlikely(handle == 0))
      return nullptr;

    auto materialsIter = s_materials.find(handle);
    if (unlikely(materialsIter == s_materials.end())) {
      Logger::warn(str::format("D3DCommonMaterial::GetCommonMaterialFromHandle: Invalid handle: ", handle));
      return nullptr;
    }

    return materialsIter->second;
  }

  void D3DCommonMaterial::EmplaceMaterial(D3DMATERIALHANDLE handle, D3DCommonMaterial* commonMaterial) {
    s_materials.emplace(std::piecewise_construct,
                        std::forward_as_tuple(handle),
                        std::forward_as_tuple(commonMaterial));
  }

  void D3DCommonMaterial::ReleaseMaterialHandle(D3DMATERIALHANDLE handle) {
    auto materialsIter = s_materials.find(handle);

    if (likely(materialsIter != s_materials.end()))
      s_materials.erase(materialsIter);
  }

}
