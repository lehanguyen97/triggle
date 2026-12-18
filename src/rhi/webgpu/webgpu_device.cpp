#include "rhi/webgpu/webgpu_device_impl.h"
#include "rhi/webgpu/webgpu_translate.h"

#include <SDL3/SDL.h>

#include <cstring>
#include <memory>
#include <string_view>
#include <utility>

namespace rhi::webgpu {

WebGPUDevice::Impl::Impl(const InitHandles& handles)
    : instance(handles.instance), adapter(handles.adapter), device(handles.device), queue(handles.queue),
      device_error_callback(handles.device_error_callback), command_buffer(*this), copy_pass(*this), render_pass(*this),
      compute_pass(*this) {}

WebGPUDevice::Impl::~Impl() {
  shutdown();
}

void WebGPUDevice::Impl::shutdown() {
  if (shutdown_done) {
    return;
  }
  shutdown_done = true;
  if (device_error_callback) {
    device_error_callback->callback = {};
  }
  cleanup_active_cmd();

  readbacks.drain_all([](ReadbackData& rb) {
    if (rb.state) {
      rb.state->destroyed = true;
      if (rb.state->buffer) {
        wgpuBufferRelease(rb.state->buffer);
        rb.state->buffer = nullptr;
      }
    }
  });
  fences.drain_all([](FenceData&) {});
  bind_groups.drain_all([](BindGroupData& bg) {
    if (bg.group) {
      wgpuBindGroupRelease(bg.group);
    }
  });
  graphics_pipelines.drain_all([](GraphicsPipelineData& gp) {
    if (gp.pipeline) {
      wgpuRenderPipelineRelease(gp.pipeline);
    }
  });
  compute_pipelines.drain_all([](ComputePipelineData& cp) {
    if (cp.pipeline) {
      wgpuComputePipelineRelease(cp.pipeline);
    }
  });
  bind_group_layouts.drain_all([](BindGroupLayoutData& bgl) {
    if (bgl.layout) {
      wgpuBindGroupLayoutRelease(bgl.layout);
    }
  });
  shaders.drain_all([](ShaderData& sh) {
    if (sh.module) {
      wgpuShaderModuleRelease(sh.module);
    }
  });
  samplers.drain_all([](SamplerData& sm) {
    if (sm.sampler) {
      wgpuSamplerRelease(sm.sampler);
    }
  });
  textures.drain_all([](TextureData& tx) {
    if (tx.view) {
      wgpuTextureViewRelease(tx.view);
    }
    if (tx.texture) {
      wgpuTextureRelease(tx.texture);
    }
  });
  buffers.drain_all([](BufferData& buf) {
    if (buf.buffer) {
      wgpuBufferRelease(buf.buffer);
    }
  });
  surfaces.drain_all([](SurfaceData& surf) {
    if (surf.surface) {
      wgpuSurfaceUnconfigure(surf.surface);
      wgpuSurfaceRelease(surf.surface);
      surf.surface = nullptr;
    }
  });

  if (push_bg) {
    wgpuBindGroupRelease(push_bg);
    push_bg = nullptr;
  }
  if (push_ring_buffer) {
    wgpuBufferRelease(push_ring_buffer);
    push_ring_buffer = nullptr;
  }
  if (push_bgl) {
    wgpuBindGroupLayoutRelease(push_bgl);
    push_bgl = nullptr;
  }
  if (empty_bgl) {
    wgpuBindGroupLayoutRelease(empty_bgl);
    empty_bgl = nullptr;
  }
  if (queue) {
    wgpuQueueRelease(queue);
    queue = nullptr;
  }
  if (device) {
    wgpuDeviceRelease(device);
    device = nullptr;
  }
  if (adapter) {
    wgpuAdapterRelease(adapter);
    adapter = nullptr;
  }
  if (instance) {
    wgpuInstanceRelease(instance);
    instance = nullptr;
  }
}

std::unique_ptr<WebGPUDevice> WebGPUDevice::create(const InitHandles& handles) {
  auto impl = std::make_unique<Impl>(handles);
  return std::unique_ptr<WebGPUDevice>(new WebGPUDevice(std::move(impl)));
}

WebGPUDevice::WebGPUDevice(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

WebGPUDevice::~WebGPUDevice() = default;

Backend WebGPUDevice::backend() const {
  return Backend::WebGPU;
}

void WebGPUDevice::tick() {
  if (impl_->instance) {
    wgpuInstanceProcessEvents(impl_->instance);
  }
}

namespace {

void on_uncaptured_device_error(WGPUDevice const*, WGPUErrorType type, WGPUStringView message, void* userdata1, void*) {
  const size_t msg_len = message.data
    ? (message.length == WGPU_STRLEN ? std::strlen(message.data) : message.length)
    : 0;
  SDL_Log("WebGPU device error (%d): %.*s", static_cast<int>(type), static_cast<int>(msg_len),
    message.data ? message.data : "");
  auto* error_state = static_cast<DeviceErrorCallbackState*>(userdata1);
  if (error_state && error_state->callback) {
    const std::string_view msg = message.data ? std::string_view(message.data, msg_len) : std::string_view{};
    error_state->callback(Error::BadState, msg);
  }
}

void on_device_lost_cleanup(WGPUDevice const*, WGPUDeviceLostReason, WGPUStringView, void* userdata1, void*) {
  std::unique_ptr<std::shared_ptr<DeviceErrorCallbackState>> guard(
    static_cast<std::shared_ptr<DeviceErrorCallbackState>*>(userdata1));
}

void on_bootstrap_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata1,
  void*) {
  std::unique_ptr<std::shared_ptr<BootstrapState>> guard(static_cast<std::shared_ptr<BootstrapState>*>(userdata1));
  if (!guard || !*guard) {
    if (device) {
      wgpuDeviceRelease(device);
    }
    return;
  }
  std::shared_ptr<BootstrapState> state = *guard;
  if (state->cancelled) {
    if (device) {
      wgpuDeviceRelease(device);
    }
    return;
  }
  if (status != WGPURequestDeviceStatus_Success || !device) {
    const std::string_view msg = message.data
      ? std::string_view(message.data, message.length == WGPU_STRLEN ? std::strlen(message.data) : message.length)
      : std::string_view("WebGPU device request failed");
    DeviceErrorFn cb = std::move(state->on_error);
    state->on_ready = {};
    if (cb) {
      cb(Error::Unsupported, msg);
    }
    return;
  }

  WebGPUDevice::InitHandles handles{};
  handles.instance = state->instance;
  handles.adapter = state->adapter;
  handles.device = device;
  handles.queue = wgpuDeviceGetQueue(device);
  handles.device_error_callback = state->device_error_callback;
  state->instance = nullptr;
  state->adapter = nullptr;

  std::unique_ptr<Device> rhi_device = WebGPUDevice::create(handles);
  DeviceReadyFn cb = std::move(state->on_ready);
  state->on_error = {};
  if (cb) {
    cb(std::move(rhi_device));
  }
}

void on_bootstrap_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata1,
  void*) {
  std::unique_ptr<std::shared_ptr<BootstrapState>> guard(static_cast<std::shared_ptr<BootstrapState>*>(userdata1));
  if (!guard || !*guard) {
    if (adapter) {
      wgpuAdapterRelease(adapter);
    }
    return;
  }
  std::shared_ptr<BootstrapState> state = *guard;
  if (state->cancelled) {
    if (adapter) {
      wgpuAdapterRelease(adapter);
    }
    return;
  }
  if (status != WGPURequestAdapterStatus_Success || !adapter) {
    const std::string_view msg = message.data
      ? std::string_view(message.data, message.length == WGPU_STRLEN ? std::strlen(message.data) : message.length)
      : std::string_view("WebGPU adapter request failed");
    DeviceErrorFn cb = std::move(state->on_error);
    state->on_ready = {};
    if (cb) {
      cb(Error::Unsupported, msg);
    }
    return;
  }

  state->adapter = adapter;

  WGPUDeviceDescriptor device_desc = WGPU_DEVICE_DESCRIPTOR_INIT;
  device_desc.label = to_wgpu_string(state->app_name.empty() ? "triggle_device" : state->app_name.c_str());
  if (state->enable_validation || (state->device_error_callback && state->device_error_callback->callback)) {
    device_desc.uncapturedErrorCallbackInfo.callback = on_uncaptured_device_error;
    device_desc.uncapturedErrorCallbackInfo.userdata1 = state->device_error_callback.get();
    // Keep the callback state alive until WGPUDevice's terminal lost event fires.
    device_desc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
    device_desc.deviceLostCallbackInfo.callback = on_device_lost_cleanup;
    device_desc.deviceLostCallbackInfo.userdata1 =
      new std::shared_ptr<DeviceErrorCallbackState>(state->device_error_callback);
  }

  auto* next_ctx = new std::shared_ptr<BootstrapState>(state);
  WGPURequestDeviceCallbackInfo cb = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
  cb.mode = WGPUCallbackMode_AllowSpontaneous;
  cb.callback = on_bootstrap_device;
  cb.userdata1 = next_ctx;
  wgpuAdapterRequestDevice(adapter, &device_desc, cb);
}

} // namespace
} // namespace rhi::webgpu

namespace rhi {

struct Bootstrap {
  std::shared_ptr<webgpu::BootstrapState> state;
};

Bootstrap* create_device_async(const DeviceDesc& desc, DeviceReadyFn on_ready, DeviceErrorFn on_error) {
  auto state = std::make_shared<webgpu::BootstrapState>();
  state->on_ready = std::move(on_ready);
  state->on_error = std::move(on_error);
  state->device_error_callback = std::make_shared<webgpu::DeviceErrorCallbackState>(
    webgpu::DeviceErrorCallbackState{desc.on_error});
  state->enable_validation = desc.enable_validation;
  if (desc.app_name != nullptr) {
    state->app_name = desc.app_name;
  }

  state->instance = wgpuCreateInstance(nullptr);
  if (!state->instance) {
    if (state->on_error) {
      state->on_error(Error::OutOfMemory, "wgpuCreateInstance failed");
    }
    return nullptr;
  }

  auto* bootstrap = new Bootstrap{state};
  auto* cb_ctx = new std::shared_ptr<webgpu::BootstrapState>(state);
  WGPURequestAdapterOptions adapter_opts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
  WGPURequestAdapterCallbackInfo cb = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
  cb.mode = WGPUCallbackMode_AllowSpontaneous;
  cb.callback = webgpu::on_bootstrap_adapter;
  cb.userdata1 = cb_ctx;
  wgpuInstanceRequestAdapter(state->instance, &adapter_opts, cb);
  return bootstrap;
}

void poll_bootstrap(Bootstrap* bootstrap) {
  if (bootstrap && bootstrap->state && bootstrap->state->instance) {
    wgpuInstanceProcessEvents(bootstrap->state->instance);
  }
}

void destroy_bootstrap(Bootstrap* bootstrap) {
  if (!bootstrap) {
    return;
  }
  if (bootstrap->state) {
    bootstrap->state->cancelled = true;
    bootstrap->state->on_ready = {};
    bootstrap->state->on_error = {};
    if (bootstrap->state->device_error_callback) {
      bootstrap->state->device_error_callback->callback = {};
    }
  }
  delete bootstrap;
}

} // namespace rhi
