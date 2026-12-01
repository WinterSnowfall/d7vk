#include <cstring>

#include "../util/util_time.h"

#include "dxvk_asynccompiler.h"
#include "dxvk_device.h"
#include "dxvk_graphics.h"
#include "dxvk_pipecompiler.h"
#include "dxvk_pipemanager.h"
#include "dxvk_spec_const.h"
#include "dxvk_state_cache.h"

namespace dxvk {

  DxvkGraphicsPipeline::DxvkGraphicsPipeline(
          DxvkPipelineManager*        pipeMgr,
          DxvkGraphicsPipelineShaders shaders)
  : m_vkd(pipeMgr->m_device->vkd()), m_pipeMgr(pipeMgr),
    m_shaders(std::move(shaders)) {
    if (m_shaders.vs  != nullptr) m_shaders.vs ->defineResourceSlots(m_slotMapping);
    if (m_shaders.tcs != nullptr) m_shaders.tcs->defineResourceSlots(m_slotMapping);
    if (m_shaders.tes != nullptr) m_shaders.tes->defineResourceSlots(m_slotMapping);
    if (m_shaders.gs  != nullptr) m_shaders.gs ->defineResourceSlots(m_slotMapping);
    if (m_shaders.fs  != nullptr) m_shaders.fs ->defineResourceSlots(m_slotMapping);

    m_slotMapping.makeDescriptorsDynamic(
      pipeMgr->m_device->options().maxNumDynamicUniformBuffers,
      pipeMgr->m_device->options().maxNumDynamicStorageBuffers);

    m_layout = new DxvkPipelineLayout(m_vkd,
      m_slotMapping, VK_PIPELINE_BIND_POINT_GRAPHICS);

    m_vsIn  = m_shaders.vs != nullptr ? m_shaders.vs->info().inputMask  : 0;
    m_fsOut = m_shaders.fs != nullptr ? m_shaders.fs->info().outputMask : 0;

    if (m_shaders.gs != nullptr && m_shaders.gs->flags().test(DxvkShaderFlag::HasTransformFeedback))
      m_flags.set(DxvkGraphicsPipelineFlag::HasTransformFeedback);

    if (m_layout->getStorageDescriptorStages())
      m_flags.set(DxvkGraphicsPipelineFlag::HasStorageDescriptors);

    m_common.msSampleShadingEnable = m_shaders.fs != nullptr && m_shaders.fs->flags().test(DxvkShaderFlag::HasSampleRateShading);
    m_common.msSampleShadingFactor = 1.0f;

    for (auto& slot : m_queuedSet)
      slot.store(0, std::memory_order_relaxed);
  }


  DxvkGraphicsPipeline::~DxvkGraphicsPipeline() {
    for (const auto& instance : m_pipelines)
      this->destroyPipeline(instance.pipeline());
  }


  Rc<DxvkShader> DxvkGraphicsPipeline::getShader(
          VkShaderStageFlagBits             stage) const {
    switch (stage) {
      case VK_SHADER_STAGE_VERTEX_BIT:                  return m_shaders.vs;
      case VK_SHADER_STAGE_GEOMETRY_BIT:                return m_shaders.gs;
      case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT:    return m_shaders.tcs;
      case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT: return m_shaders.tes;
      case VK_SHADER_STAGE_FRAGMENT_BIT:                return m_shaders.fs;
      default:
        return nullptr;
    }
  }


  VkPipeline DxvkGraphicsPipeline::getPipelineHandle(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass) {
    DxvkGraphicsPipelineInstance* instance = this->findInstanceLockFree(state, renderPass);

    if (likely(instance != nullptr))
      return instance->pipeline();

    if (!this->validatePipelineState(state, true))
      return VK_NULL_HANDLE;

    // Async substitutes nothing, so the draw is skipped until the real
    // pipeline exists. The queued set is what keeps a state vector from
    // being handed to the compiler again on every subsequent draw while
    // it is still compiling; without it the queue would grow without
    // bound from repeated draws of the same state.
    if (m_pipeMgr->m_async != nullptr) {
      size_t h    = computeInstanceHash(state, renderPass);
      uint32_t qs = uint32_t(h) & QueuedSetMask;
      size_t expected = 0;
      if (m_queuedSet[qs].compare_exchange_strong(expected, h,
              std::memory_order_acq_rel, std::memory_order_relaxed)) {
        m_pipeMgr->m_async->queueCompilation(this, state, renderPass);
      } else if (expected != h) {
        uint32_t qs2 = ((qs >> 7) ^ qs ^ 0x55u) & QueuedSetMask;
        expected = 0;
        if (m_queuedSet[qs2].compare_exchange_strong(expected, h,
                std::memory_order_acq_rel, std::memory_order_relaxed)) {
          m_pipeMgr->m_async->queueCompilation(this, state, renderPass);
        }
      }
      return VK_NULL_HANDLE;
    }

    VkPipeline fallback = this->findFallback(renderPass);

    if (fallback != VK_NULL_HANDLE && m_pipeMgr->m_dyasync != nullptr) {
      size_t h    = computeInstanceHash(state, renderPass);
      uint32_t qs = uint32_t(h) & QueuedSetMask;
      size_t expected = 0;
      if (m_queuedSet[qs].compare_exchange_strong(expected, h,
              std::memory_order_acq_rel, std::memory_order_relaxed)) {
        if (!m_pipeMgr->m_dyasync->queueCompilation(
              this, state, renderPass, DxvkPipelinePriority::Live)) {
          m_queuedSet[qs].store(0, std::memory_order_release);
        }
      } else if (expected != h) {
        uint32_t qs2 = ((qs >> 7) ^ qs ^ 0x55u) & QueuedSetMask;
        expected = 0;
        if (m_queuedSet[qs2].compare_exchange_strong(expected, h,
                std::memory_order_acq_rel, std::memory_order_relaxed)) {
          if (!m_pipeMgr->m_dyasync->queueCompilation(
                this, state, renderPass, DxvkPipelinePriority::Live)) {
            m_queuedSet[qs2].store(0, std::memory_order_release);
          }
        }
      }
      return fallback;
    }

    instance = this->findInstanceLockFree(state, renderPass);
    if (instance != nullptr)
      return instance->pipeline();

    instance = this->createInstance(state, renderPass);
    this->writePipelineStateToCache(state, renderPass->format());

    if (instance == nullptr)
      return VK_NULL_HANDLE;

    return instance->pipeline();
  }


  bool DxvkGraphicsPipeline::compilePipeline(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass) {
    if (!this->validatePipelineState(state, false))
      return false;

    if (this->findInstanceLockFree(state, renderPass) != nullptr)
      return false;

    auto* instance = this->createInstance(state, renderPass);
    bool result = (instance != nullptr);

    size_t h    = computeInstanceHash(state, renderPass);
    uint32_t qs = uint32_t(h) & QueuedSetMask;
    size_t current = m_queuedSet[qs].load(std::memory_order_acquire);
    if (current == h)
      m_queuedSet[qs].compare_exchange_strong(current, size_t(0),
        std::memory_order_release, std::memory_order_relaxed);
    uint32_t qs2 = ((qs >> 7) ^ qs ^ 0x55u) & QueuedSetMask;
    current = m_queuedSet[qs2].load(std::memory_order_acquire);
    if (current == h)
      m_queuedSet[qs2].compare_exchange_strong(current, size_t(0),
        std::memory_order_release, std::memory_order_relaxed);

    return result;
  }


  size_t DxvkGraphicsPipeline::computeInstanceHash(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass) {
    DxvkHashState hash;
    hash.add(reinterpret_cast<uintptr_t>(renderPass));
    const auto* data = reinterpret_cast<const uint8_t*>(&state);
    size_t remaining = sizeof(state);
    size_t offset = 0;
    while (remaining >= sizeof(size_t)) {
      size_t word;
      std::memcpy(&word, data + offset, sizeof(size_t));
      hash.add(word);
      offset    += sizeof(size_t);
      remaining -= sizeof(size_t);
    }
    if (remaining > 0) {
      size_t word = 0;
      std::memcpy(&word, data + offset, remaining);
      hash.add(word);
    }
    size_t h = static_cast<size_t>(hash);
    return h == 0 ? 1 : h;
  }


  DxvkGraphicsPipelineInstance* DxvkGraphicsPipeline::findInstanceLockFree(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass) {
    size_t h = computeInstanceHash(state, renderPass);

    for (uint32_t i = 0; i < MaxProbeDistance; i++) {
      uint32_t slot = (uint32_t(h) + i) & InstanceMapMask;
      size_t stored = m_instanceMap[slot].hash.load(std::memory_order_acquire);

      if (stored == 0)
        break;

      if (stored == h) {
        auto* inst = m_instanceMap[slot].instance.load(std::memory_order_acquire);
        if (inst != nullptr && inst->isCompatible(state, renderPass))
          return inst;
      }
    }

    if (!m_instanceMapOverflow.load(std::memory_order_acquire))
      return nullptr;

    size_t h2 = (h ^ (h >> 16)) * 0x45d9f3bu;
    for (uint32_t i = 0; i < OverflowProbeMax; i++) {
      uint32_t slot = (uint32_t(h2) + i) & OverflowMapMask;
      size_t stored = m_overflowMap[slot].hash.load(std::memory_order_acquire);

      if (stored == 0)
        return nullptr;

      if (stored == h) {
        auto* inst = m_overflowMap[slot].instance.load(std::memory_order_acquire);
        if (inst != nullptr && inst->isCompatible(state, renderPass))
          return inst;
      }
    }

    return nullptr;
  }


  void DxvkGraphicsPipeline::insertInstanceToMap(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass,
    DxvkGraphicsPipelineInstance*         inst) {
    size_t h = computeInstanceHash(state, renderPass);

    for (uint32_t i = 0; i < MaxProbeDistance; i++) {
      uint32_t slot = (uint32_t(h) + i) & InstanceMapMask;
      size_t expected = 0;

      if (m_instanceMap[slot].hash.compare_exchange_strong(
              expected, h, std::memory_order_acq_rel)) {
        m_instanceMap[slot].instance.store(inst, std::memory_order_release);
        return;
      }

      if (expected == h) {
        auto* existing = m_instanceMap[slot].instance.load(std::memory_order_acquire);
        if (existing != nullptr) {
          if (existing->isCompatible(state, renderPass))
            return;
          continue;
        }
        m_instanceMap[slot].instance.store(inst, std::memory_order_release);
        return;
      }
    }

    m_instanceMapOverflow.store(true, std::memory_order_release);

    size_t h2 = (h ^ (h >> 16)) * 0x45d9f3bu;
    for (uint32_t i = 0; i < OverflowProbeMax; i++) {
      uint32_t slot = (uint32_t(h2) + i) & OverflowMapMask;
      size_t expected = 0;

      if (m_overflowMap[slot].hash.compare_exchange_strong(
              expected, h, std::memory_order_acq_rel)) {
        m_overflowMap[slot].instance.store(inst, std::memory_order_release);
        return;
      }

      if (expected == h) {
        auto* existing = m_overflowMap[slot].instance.load(std::memory_order_acquire);
        if (existing != nullptr) {
          if (existing->isCompatible(state, renderPass))
            return;
          continue;
        }
        m_overflowMap[slot].instance.store(inst, std::memory_order_release);
        return;
      }
    }
  }


  DxvkGraphicsPipelineInstance* DxvkGraphicsPipeline::createInstance(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass) {
    auto* existing = this->findInstanceLockFree(state, renderPass);
    if (existing != nullptr)
      return existing;

    VkPipeline pipeline = this->createPipeline(state, renderPass);

    existing = this->findInstanceLockFree(state, renderPass);
    if (existing != nullptr) {
      this->destroyPipeline(pipeline);
      return existing;
    }

    m_pipeMgr->m_numGraphicsPipelines += 1;
    auto& inst = *m_pipelines.emplace(state, renderPass, pipeline);

    this->insertInstanceToMap(state, renderPass, &inst);

    if (pipeline != VK_NULL_HANDLE && !m_hasBasePipeline.load(std::memory_order_acquire)) {
      VkPipeline expected = VK_NULL_HANDLE;
      if (m_basePipeline.compare_exchange_strong(expected, pipeline,
              std::memory_order_release, std::memory_order_relaxed))
        m_hasBasePipeline.store(true, std::memory_order_release);
    }

    if (pipeline != VK_NULL_HANDLE) {
      uintptr_t key = computeFallbackKey(renderPass);
      size_t base = size_t(key) & FallbackMapMask;

      for (uint32_t i = 0; i < FallbackProbeMax; i++) {
        size_t slot = (base + i) & FallbackMapMask;
        uintptr_t stored = m_fallbackMap[slot].key.load(std::memory_order_relaxed);

        if (stored == key) {
          m_fallbackMap[slot].pipeline.store(pipeline, std::memory_order_release);
          m_fallbackMap[slot].used.store(1, std::memory_order_relaxed);
          break;
        }

        uintptr_t expected = 0;
        if (stored == 0 && m_fallbackMap[slot].key.compare_exchange_strong(
                expected, key, std::memory_order_acq_rel)) {
          m_fallbackMap[slot].pipeline.store(pipeline, std::memory_order_release);
          m_fallbackMap[slot].used.store(1, std::memory_order_relaxed);
          break;
        }

        if (i == FallbackProbeMax - 1) {
          uint32_t evictIdx = m_fallbackEvictCounter.fetch_add(1, std::memory_order_relaxed) % FallbackProbeMax;
          size_t evictSlot = (base + evictIdx) & FallbackMapMask;
          m_fallbackMap[evictSlot].key.store(key, std::memory_order_release);
          m_fallbackMap[evictSlot].pipeline.store(pipeline, std::memory_order_release);
          m_fallbackMap[evictSlot].used.store(1, std::memory_order_relaxed);
        }
      }
    }

    return &inst;
  }


  DxvkGraphicsPipelineInstance* DxvkGraphicsPipeline::findInstance(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass) {
    for (auto& instance : m_pipelines) {
      if (instance.isCompatible(state, renderPass))
        return &instance;
    }

    return nullptr;
  }


  uintptr_t DxvkGraphicsPipeline::computeFallbackKey(
    const DxvkRenderPass*                renderPass) {
    uintptr_t key = reinterpret_cast<uintptr_t>(renderPass);
    key = ((key >> 16) ^ key) * 0x45d9f3bu;
    key = ((key >> 16) ^ key) * 0x45d9f3bu;
    key = (key >> 16) ^ key;
    return key;
  }

  VkPipeline DxvkGraphicsPipeline::findFallback(
    const DxvkRenderPass*                renderPass) {
    uintptr_t key = computeFallbackKey(renderPass);
    size_t base = size_t(key) & FallbackMapMask;

    for (uint32_t i = 0; i < FallbackProbeMax; i++) {
      size_t slot = (base + i) & FallbackMapMask;
      uintptr_t stored = m_fallbackMap[slot].key.load(std::memory_order_acquire);

      if (stored == key) {
        VkPipeline p = m_fallbackMap[slot].pipeline.load(std::memory_order_acquire);
        if (p != VK_NULL_HANDLE) {
          m_fallbackMap[slot].used.store(1, std::memory_order_relaxed);
          return p;
        }
      }

      if (stored == 0)
        return VK_NULL_HANDLE;
    }

    return VK_NULL_HANDLE;
  }


  VkPipeline DxvkGraphicsPipeline::createPipeline(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPass*                renderPass) const {
    if (Logger::logLevel() <= LogLevel::Debug) {
      Logger::debug("Compiling graphics pipeline...");
      this->logPipelineState(LogLevel::Debug, state);
    }

    // Render pass format and image layouts
    DxvkRenderPassFormat passFormat = renderPass->format();

    // Set up dynamic states as needed
    std::array<VkDynamicState, 6> dynamicStates;
    uint32_t                      dynamicStateCount = 0;

    dynamicStates[dynamicStateCount++] = VK_DYNAMIC_STATE_VIEWPORT;
    dynamicStates[dynamicStateCount++] = VK_DYNAMIC_STATE_SCISSOR;

    if (state.useDynamicDepthBias())
      dynamicStates[dynamicStateCount++] = VK_DYNAMIC_STATE_DEPTH_BIAS;

    if (state.useDynamicDepthBounds())
      dynamicStates[dynamicStateCount++] = VK_DYNAMIC_STATE_DEPTH_BOUNDS;

    if (state.useDynamicBlendConstants())
      dynamicStates[dynamicStateCount++] = VK_DYNAMIC_STATE_BLEND_CONSTANTS;

    if (state.useDynamicStencilRef())
      dynamicStates[dynamicStateCount++] = VK_DYNAMIC_STATE_STENCIL_REFERENCE;

    // Figure out the actual sample count to use
    VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT;

    if (state.ms.sampleCount())
      sampleCount = VkSampleCountFlagBits(state.ms.sampleCount());
    else if (state.rs.sampleCount())
      sampleCount = VkSampleCountFlagBits(state.rs.sampleCount());

    // Set up some specialization constants
    DxvkSpecConstants specData;
    specData.set(uint32_t(DxvkSpecConstantId::RasterizerSampleCount), sampleCount, VK_SAMPLE_COUNT_1_BIT);

    for (uint32_t i = 0; i < m_layout->bindingCount(); i++)
      specData.set(i, state.bsBindingMask.test(i), true);

    for (uint32_t i = 0; i < MaxNumRenderTargets; i++) {
      if ((m_fsOut & (1 << i)) != 0) {
        specData.set(uint32_t(DxvkSpecConstantId::ColorComponentMappings) + i,
          state.omSwizzle[i].rIndex() << 0 | state.omSwizzle[i].gIndex() << 4 |
          state.omSwizzle[i].bIndex() << 8 | state.omSwizzle[i].aIndex() << 12, 0x3210u);
      }
    }

    for (uint32_t i = 0; i < MaxNumSpecConstants; i++)
      specData.set(getSpecId(i), state.sc.specConstants[i], 0u);

    VkSpecializationInfo specInfo = specData.getSpecInfo();

    auto vsm  = createShaderModule(m_shaders.vs,  state);
    auto tcsm = createShaderModule(m_shaders.tcs, state);
    auto tesm = createShaderModule(m_shaders.tes, state);
    auto gsm  = createShaderModule(m_shaders.gs,  state);
    auto fsm  = createShaderModule(m_shaders.fs,  state);

    std::vector<VkPipelineShaderStageCreateInfo> stages;
    if (vsm)  stages.push_back(vsm.stageInfo(&specInfo));
    if (tcsm) stages.push_back(tcsm.stageInfo(&specInfo));
    if (tesm) stages.push_back(tesm.stageInfo(&specInfo));
    if (gsm)  stages.push_back(gsm.stageInfo(&specInfo));
    if (fsm)  stages.push_back(fsm.stageInfo(&specInfo));

    // Fix up color write masks using the component mappings
    std::array<VkPipelineColorBlendAttachmentState, MaxNumRenderTargets> omBlendAttachments;

    const VkColorComponentFlags fullMask
      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
      | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    // Must match the color attachment count of the render pass
    uint32_t omBlendCount = 0;

    for (uint32_t i = 0; i < MaxNumRenderTargets; i++) {
      auto formatInfo = imageFormatInfo(passFormat.color[i].format);
      omBlendAttachments[i] = state.omBlend[i].state();

      if (passFormat.color[i].format != VK_FORMAT_UNDEFINED)
        omBlendCount = i + 1;

      if (!(m_fsOut & (1 << i)) || !formatInfo) {
        omBlendAttachments[i].colorWriteMask = 0;
      } else {
        if (omBlendAttachments[i].colorWriteMask != fullMask) {
          omBlendAttachments[i].colorWriteMask = util::remapComponentMask(
            state.omBlend[i].colorWriteMask(), state.omSwizzle[i].mapping());
        }

        omBlendAttachments[i].colorWriteMask &= formatInfo->componentMask;

        if (omBlendAttachments[i].colorWriteMask == formatInfo->componentMask) {
          omBlendAttachments[i].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                                               | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        }
      }
    }

    // Generate per-instance attribute divisors
    std::array<VkVertexInputBindingDivisorDescriptionEXT, MaxNumVertexBindings> viDivisorDesc;
    uint32_t                                                                    viDivisorCount = 0;

    for (uint32_t i = 0; i < state.il.bindingCount(); i++) {
      if (state.ilBindings[i].inputRate() == VK_VERTEX_INPUT_RATE_INSTANCE
       && state.ilBindings[i].divisor()   != 1) {
        // A zero divisor makes every instance read the first element and
        // needs a feature bit older extension revisions do not have. Using
        // the default instance rate instead draws too many unique
        // instances, which is far less wrong than an invalid pipeline.
        if (!state.ilBindings[i].divisor()
         && !m_pipeMgr->m_device->features().extVertexAttributeDivisor.vertexAttributeInstanceRateZeroDivisor)
          continue;

        const uint32_t id = viDivisorCount++;

        viDivisorDesc[id].binding = i; /* see below */
        viDivisorDesc[id].divisor = state.ilBindings[i].divisor();
      }
    }

    int32_t rasterizedStream = m_shaders.gs != nullptr
      ? m_shaders.gs->info().xfbRasterizedStream
      : 0;

    // Compact vertex bindings so that we can more easily update vertex buffers
    std::array<VkVertexInputAttributeDescription, MaxNumVertexAttributes> viAttribs;
    std::array<VkVertexInputBindingDescription,   MaxNumVertexBindings>   viBindings;
    std::array<uint32_t,                          MaxNumVertexBindings>   viBindingMap = { };

    for (uint32_t i = 0; i < state.il.bindingCount(); i++) {
      viBindings[i] = state.ilBindings[i].description();
      viBindings[i].binding = i;
      viBindingMap[state.ilBindings[i].binding()] = i;
    }

    for (uint32_t i = 0; i < state.il.attributeCount(); i++) {
      viAttribs[i] = state.ilAttributes[i].description();
      viAttribs[i].binding = viBindingMap[state.ilAttributes[i].binding()];
    }

    VkPipelineVertexInputDivisorStateCreateInfoEXT viDivisorInfo;
    viDivisorInfo.sType                     = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT;
    viDivisorInfo.pNext                     = nullptr;
    viDivisorInfo.vertexBindingDivisorCount = viDivisorCount;
    viDivisorInfo.pVertexBindingDivisors    = viDivisorDesc.data();

    VkPipelineVertexInputStateCreateInfo viInfo;
    viInfo.sType                            = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    viInfo.pNext                            = &viDivisorInfo;
    viInfo.flags                            = 0;
    viInfo.vertexBindingDescriptionCount    = state.il.bindingCount();
    viInfo.pVertexBindingDescriptions       = viBindings.data();
    viInfo.vertexAttributeDescriptionCount  = state.il.attributeCount();
    viInfo.pVertexAttributeDescriptions     = viAttribs.data();

    if (viDivisorCount == 0)
      viInfo.pNext = viDivisorInfo.pNext;

    // TODO remove this once the extension is widely supported
    if (!m_pipeMgr->m_device->features().extVertexAttributeDivisor.vertexAttributeInstanceRateDivisor)
      viInfo.pNext = viDivisorInfo.pNext;

    VkPipelineInputAssemblyStateCreateInfo iaInfo;
    iaInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    iaInfo.pNext                  = nullptr;
    iaInfo.flags                  = 0;
    iaInfo.topology               = state.ia.primitiveTopology();
    iaInfo.primitiveRestartEnable = state.ia.primitiveRestart();

    VkPipelineTessellationStateCreateInfo tsInfo;
    tsInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
    tsInfo.pNext                  = nullptr;
    tsInfo.flags                  = 0;
    tsInfo.patchControlPoints     = state.ia.patchVertexCount();

    VkPipelineViewportStateCreateInfo vpInfo;
    vpInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vpInfo.pNext                  = nullptr;
    vpInfo.flags                  = 0;
    vpInfo.viewportCount          = state.rs.viewportCount();
    vpInfo.pViewports             = nullptr;
    vpInfo.scissorCount           = state.rs.viewportCount();
    vpInfo.pScissors              = nullptr;

    VkPipelineRasterizationConservativeStateCreateInfoEXT conservativeInfo;
    conservativeInfo.sType        = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT;
    conservativeInfo.pNext        = nullptr;
    conservativeInfo.flags        = 0;
    conservativeInfo.conservativeRasterizationMode = state.rs.conservativeMode();
    conservativeInfo.extraPrimitiveOverestimationSize = 0.0f;

    VkPipelineRasterizationStateStreamCreateInfoEXT xfbStreamInfo;
    xfbStreamInfo.sType           = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_STREAM_CREATE_INFO_EXT;
    xfbStreamInfo.pNext           = nullptr;
    xfbStreamInfo.flags           = 0;
    xfbStreamInfo.rasterizationStream = uint32_t(rasterizedStream);

    VkPipelineRasterizationDepthClipStateCreateInfoEXT rsDepthClipInfo;
    rsDepthClipInfo.sType         = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_DEPTH_CLIP_STATE_CREATE_INFO_EXT;
    rsDepthClipInfo.pNext         = nullptr;
    rsDepthClipInfo.flags         = 0;
    rsDepthClipInfo.depthClipEnable = state.rs.depthClipEnable();

    VkPipelineRasterizationStateCreateInfo rsInfo;
    rsInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rsInfo.pNext                  = nullptr;
    rsInfo.flags                  = 0;
    rsInfo.depthClampEnable       = VK_TRUE;
    rsInfo.rasterizerDiscardEnable = rasterizedStream < 0;
    rsInfo.polygonMode            = state.rs.polygonMode();
    rsInfo.cullMode               = state.rs.cullMode();
    rsInfo.frontFace              = state.rs.frontFace();
    rsInfo.depthBiasEnable        = state.rs.depthBiasEnable();
    rsInfo.depthBiasConstantFactor= 0.0f;
    rsInfo.depthBiasClamp         = 0.0f;
    rsInfo.depthBiasSlopeFactor   = 0.0f;
    rsInfo.lineWidth              = 1.0f;

    if (rasterizedStream > 0)
      xfbStreamInfo.pNext = std::exchange(rsInfo.pNext, &xfbStreamInfo);

    if (conservativeInfo.conservativeRasterizationMode != VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT)
      conservativeInfo.pNext = std::exchange(rsInfo.pNext, &conservativeInfo);

    if (m_pipeMgr->m_device->features().extDepthClipEnable.depthClipEnable)
      rsDepthClipInfo.pNext = std::exchange(rsInfo.pNext, &rsDepthClipInfo);
    else
      rsInfo.depthClampEnable = !state.rs.depthClipEnable();

    uint32_t sampleMask = state.ms.sampleMask();

    VkPipelineMultisampleStateCreateInfo msInfo;
    msInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msInfo.pNext                  = nullptr;
    msInfo.flags                  = 0;
    msInfo.rasterizationSamples   = sampleCount;
    msInfo.sampleShadingEnable    = m_common.msSampleShadingEnable;
    msInfo.minSampleShading       = m_common.msSampleShadingFactor;
    msInfo.pSampleMask            = &sampleMask;
    msInfo.alphaToCoverageEnable  = state.ms.enableAlphaToCoverage();
    msInfo.alphaToOneEnable       = VK_FALSE;

    VkPipelineDepthStencilStateCreateInfo dsInfo;
    dsInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    dsInfo.pNext                  = nullptr;
    dsInfo.flags                  = 0;
    dsInfo.depthTestEnable        = state.ds.enableDepthTest();
    dsInfo.depthWriteEnable       = state.ds.enableDepthWrite() && !util::isDepthReadOnlyLayout(passFormat.depth.layout);
    dsInfo.depthCompareOp         = state.ds.depthCompareOp();
    dsInfo.depthBoundsTestEnable  = state.ds.enableDepthBoundsTest();
    dsInfo.stencilTestEnable      = state.ds.enableStencilTest();
    dsInfo.front                  = state.dsFront.state();
    dsInfo.back                   = state.dsBack.state();
    dsInfo.minDepthBounds         = 0.0f;
    dsInfo.maxDepthBounds         = 1.0f;

    VkPipelineColorBlendStateCreateInfo cbInfo;
    cbInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cbInfo.pNext                  = nullptr;
    cbInfo.flags                  = 0;
    cbInfo.logicOpEnable          = state.om.enableLogicOp();
    cbInfo.logicOp                = state.om.logicOp();
    cbInfo.attachmentCount        = omBlendCount;
    cbInfo.pAttachments           = omBlendAttachments.data();

    for (uint32_t i = 0; i < 4; i++)
      cbInfo.blendConstants[i] = 0.0f;

    VkPipelineDynamicStateCreateInfo dyInfo;
    dyInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyInfo.pNext                  = nullptr;
    dyInfo.flags                  = 0;
    dyInfo.dynamicStateCount      = dynamicStateCount;
    dyInfo.pDynamicStates         = dynamicStates.data();

    VkGraphicsPipelineCreateInfo info;
    info.sType                    = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext                    = nullptr;
    info.flags                    = 0;
    info.stageCount               = stages.size();
    info.pStages                  = stages.data();
    info.pVertexInputState        = &viInfo;
    info.pInputAssemblyState      = &iaInfo;
    info.pTessellationState       = &tsInfo;
    info.pViewportState           = &vpInfo;
    info.pRasterizationState      = &rsInfo;
    info.pMultisampleState        = &msInfo;
    info.pDepthStencilState       = &dsInfo;
    info.pColorBlendState         = &cbInfo;
    info.pDynamicState            = &dyInfo;
    info.layout                   = m_layout->pipelineLayout();
    info.renderPass               = renderPass->getDefaultHandle();
    info.subpass                  = 0;
    VkPipeline base = m_basePipeline.load(std::memory_order_acquire);
    if (base != VK_NULL_HANDLE)
      info.flags |= VK_PIPELINE_CREATE_DERIVATIVE_BIT;
    else
      info.flags |= VK_PIPELINE_CREATE_ALLOW_DERIVATIVES_BIT;
    info.basePipelineHandle       = base;
    info.basePipelineIndex        = -1;

    if (tsInfo.patchControlPoints == 0)
      info.pTessellationState = nullptr;

    // Time pipeline compilation for debugging purposes
    dxvk::high_resolution_clock::time_point t0, t1;

    if (Logger::logLevel() <= LogLevel::Debug)
      t0 = dxvk::high_resolution_clock::now();

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (m_vkd->vkCreateGraphicsPipelines(m_vkd->device(),
          m_pipeMgr->m_cache->handle(), 1, &info, nullptr, &pipeline) != VK_SUCCESS) {
      Logger::err("DxvkGraphicsPipeline: Failed to compile pipeline");
      this->logPipelineState(LogLevel::Error, state);
      return VK_NULL_HANDLE;
    }

    if (Logger::logLevel() <= LogLevel::Debug) {
      t1 = dxvk::high_resolution_clock::now();
      auto td = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0);
      Logger::debug(str::format("DxvkGraphicsPipeline: Finished in ", td.count(), " ms"));
    }

    return pipeline;
  }


  void DxvkGraphicsPipeline::destroyPipeline(VkPipeline pipeline) const {
    m_vkd->vkDestroyPipeline(m_vkd->device(), pipeline, nullptr);
  }


  DxvkShaderModule DxvkGraphicsPipeline::createShaderModule(
    const Rc<DxvkShader>&                shader,
    const DxvkGraphicsPipelineStateInfo& state) const {
    if (shader == nullptr)
      return DxvkShaderModule();

    const DxvkShaderCreateInfo& shaderInfo = shader->info();
    DxvkShaderModuleCreateInfo info;

    // Fix up fragment shader outputs for dual-source blending
    if (shaderInfo.stage == VK_SHADER_STAGE_FRAGMENT_BIT) {
      info.fsDualSrcBlend = state.omBlend[0].blendEnable() && (
        util::isDualSourceBlendFactor(state.omBlend[0].srcColorBlendFactor()) ||
        util::isDualSourceBlendFactor(state.omBlend[0].dstColorBlendFactor()) ||
        util::isDualSourceBlendFactor(state.omBlend[0].srcAlphaBlendFactor()) ||
        util::isDualSourceBlendFactor(state.omBlend[0].dstAlphaBlendFactor()));
    }

    // Deal with undefined shader inputs
    uint32_t consumedInputs = shaderInfo.inputMask;
    uint32_t providedInputs = 0;

    if (shaderInfo.stage == VK_SHADER_STAGE_VERTEX_BIT) {
      for (uint32_t i = 0; i < state.il.attributeCount(); i++)
        providedInputs |= 1u << state.ilAttributes[i].location();
    } else if (shaderInfo.stage != VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT) {
      auto prevStage = getPrevStageShader(shaderInfo.stage);
      providedInputs = prevStage->info().outputMask;
    } else {
      // Technically not correct, but this
      // would need a lot of extra care
      providedInputs = consumedInputs;
    }

    info.undefinedInputs = (providedInputs & consumedInputs) ^ consumedInputs;
    return shader->createShaderModule(m_vkd, m_slotMapping, info);
  }


  Rc<DxvkShader> DxvkGraphicsPipeline::getPrevStageShader(VkShaderStageFlagBits stage) const {
    if (stage == VK_SHADER_STAGE_VERTEX_BIT)
      return nullptr;

    if (stage == VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT)
      return m_shaders.tcs;

    Rc<DxvkShader> result = m_shaders.vs;

    if (stage == VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT)
      return result;

    if (m_shaders.tes != nullptr)
      result = m_shaders.tes;

    if (stage == VK_SHADER_STAGE_GEOMETRY_BIT)
      return result;

    if (m_shaders.gs != nullptr)
      result = m_shaders.gs;

    return result;
  }


  bool DxvkGraphicsPipeline::validatePipelineState(
    const DxvkGraphicsPipelineStateInfo&  state,
          bool                            trusted) const {
    // Tessellation shaders and patches must be used together
    bool hasPatches = state.ia.primitiveTopology() == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;

    bool hasTcs = m_shaders.tcs != nullptr;
    bool hasTes = m_shaders.tes != nullptr;

    if (hasPatches != hasTcs || hasPatches != hasTes)
      return false;

    // Filter out undefined primitive topologies
    if (state.ia.primitiveTopology() == VK_PRIMITIVE_TOPOLOGY_MAX_ENUM)
      return false;

    // Prevent unintended out-of-bounds access to the IL arrays
    if (state.il.attributeCount() > DxvkLimits::MaxNumVertexAttributes
     || state.il.bindingCount()   > DxvkLimits::MaxNumVertexBindings)
      return false;

    // Exit here on the fast path, perform more thorough validation if
    // the state vector comes from an untrusted source (i.e. the cache)
    if (trusted)
      return true;

    // Validate shaders
    if (!m_shaders.validate()) {
      Logger::err("Invalid pipeline: Shader types do not match stage");
      return false;
    }

    // Validate vertex input layout
    const DxvkDevice* device = m_pipeMgr->m_device;
    uint32_t ilLocationMask = 0;
    uint32_t ilBindingMask = 0;

    for (uint32_t i = 0; i < state.il.bindingCount(); i++)
      ilBindingMask |= 1u << state.ilBindings[i].binding();

    for (uint32_t i = 0; i < state.il.attributeCount(); i++) {
      const DxvkIlAttribute& attribute = state.ilAttributes[i];

      if (ilLocationMask & (1u << attribute.location())) {
        Logger::err(str::format("Invalid pipeline: Vertex location ", attribute.location(), " defined twice"));
        return false;
      }

      if (!(ilBindingMask & (1u << attribute.binding()))) {
        Logger::err(str::format("Invalid pipeline: Vertex binding ", attribute.binding(), " not defined"));
        return false;
      }

      VkFormatProperties formatInfo = device->adapter()->formatProperties(attribute.format());

      if (!(formatInfo.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)) {
        Logger::err(str::format("Invalid pipeline: Format ", attribute.format(), " not supported for vertex buffers"));
        return false;
      }

      ilLocationMask |= 1u << attribute.location();
    }

    // Validate rasterization state
    if (state.rs.conservativeMode() != VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT) {
      if (!device->extensions().extConservativeRasterization) {
        Logger::err("Conservative rasterization not supported by device");
        return false;
      }

      if (state.rs.conservativeMode() == VK_CONSERVATIVE_RASTERIZATION_MODE_UNDERESTIMATE_EXT
       && !device->properties().extConservativeRasterization.primitiveUnderestimation) {
        Logger::err("Primitive underestimation not supported by device");
        return false;
      }
    }

    // Validate depth-stencil state
    if (state.ds.enableDepthBoundsTest() && !device->features().core.features.depthBounds) {
      Logger::err("Depth bounds not supported by device");
      return false;
    }

    return true;
  }


  void DxvkGraphicsPipeline::writePipelineStateToCache(
    const DxvkGraphicsPipelineStateInfo& state,
    const DxvkRenderPassFormat&          format) const {
    if (m_pipeMgr->m_stateCache == nullptr)
      return;

    DxvkStateCacheKey key;
    if (m_shaders.vs  != nullptr) key.vs = m_shaders.vs->getShaderKey();
    if (m_shaders.tcs != nullptr) key.tcs = m_shaders.tcs->getShaderKey();
    if (m_shaders.tes != nullptr) key.tes = m_shaders.tes->getShaderKey();
    if (m_shaders.gs  != nullptr) key.gs = m_shaders.gs->getShaderKey();
    if (m_shaders.fs  != nullptr) key.fs = m_shaders.fs->getShaderKey();

    m_pipeMgr->m_stateCache->addGraphicsPipeline(key, state, format);
  }


  void DxvkGraphicsPipeline::logPipelineState(
          LogLevel                       level,
    const DxvkGraphicsPipelineStateInfo& state) const {
    if (m_shaders.vs  != nullptr) Logger::log(level, str::format("  vs  : ", m_shaders.vs ->debugName()));
    if (m_shaders.tcs != nullptr) Logger::log(level, str::format("  tcs : ", m_shaders.tcs->debugName()));
    if (m_shaders.tes != nullptr) Logger::log(level, str::format("  tes : ", m_shaders.tes->debugName()));
    if (m_shaders.gs  != nullptr) Logger::log(level, str::format("  gs  : ", m_shaders.gs ->debugName()));
    if (m_shaders.fs  != nullptr) Logger::log(level, str::format("  fs  : ", m_shaders.fs ->debugName()));

    for (uint32_t i = 0; i < state.il.attributeCount(); i++) {
      const auto& attr = state.ilAttributes[i];
      Logger::log(level, str::format("  attr ", i, " : location ", attr.location(), ", binding ", attr.binding(), ", format ", attr.format(), ", offset ", attr.offset()));
    }
    for (uint32_t i = 0; i < state.il.bindingCount(); i++) {
      const auto& bind = state.ilBindings[i];
      Logger::log(level, str::format("  binding ", i, " : binding ", bind.binding(), ", stride ", bind.stride(), ", rate ", bind.inputRate(), ", divisor ", bind.divisor()));
    }

    // TODO log more pipeline state
  }

}
