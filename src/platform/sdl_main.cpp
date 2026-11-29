#define SDL_MAIN_USE_CALLBACKS 1

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_vulkan.h>

#include "platform/quad_layout.h"
#include "quad_spv.h"
#include "quad_types.h"
#include "rhi/rhi.h"
#include "rhi/vulkan/vk_device.h"

#include <charconv>
#include <cstdint>
#include <cstring>
#include <new>
#include <optional>
#include <system_error>

namespace {
constexpr int WINDOW_WIDTH = 800;
constexpr int WINDOW_HEIGHT = 600;

enum class WindowSmokeStep {
  Resize,
  Minimize,
  Restore,
  Hide,
  Show,
  ZeroSize,
  Recover,
  RapidResize,
  Done,
};

enum class WindowSmokeResult { Render, Skip, Failure };
enum class FrameResult { Rendered, Skipped, Failed };

bool log_rerr(const char* operation, RErr result) {
  if (result == RErr::Ok) {
    return true;
  }
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s failed: %d", operation, static_cast<int32_t>(result));
  return false;
}

bool log_sdl_failure(const char* operation) {
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s failed: %s", operation, SDL_GetError());
  return false;
}

class SdlApplication {
public:
  bool initialize(int argc, char* argv[]) {
    if (!parse_options(argc, argv)) {
      return false;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      return log_sdl_failure("SDL_Init(SDL_INIT_VIDEO)");
    }
    video_initialized = true;

    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
      return log_sdl_failure("SDL_Vulkan_LoadLibrary");
    }
    vulkan_loader_loaded = true;

    window = SDL_CreateWindow("Triggle", WINDOW_WIDTH, WINDOW_HEIGHT, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!window) {
      return log_sdl_failure("SDL_CreateWindow");
    }

    device_init_attempted = true;
    if (!log_rerr("VulkanDevice::init", device.init(window))) {
      return false;
    }
    device_initialized = true;
    return create_resources();
  }

  SDL_AppResult iterate() {
    if (frame_limit && frame_iterations >= *frame_limit) {
      return SDL_APP_SUCCESS;
    }
    ++frame_iterations;
    if (window_smoke && frame_iterations > 240) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "window smoke exceeded 240 iterations");
      return SDL_APP_FAILURE;
    }

    if (window_smoke) {
      const WindowSmokeResult smoke_result = advance_window_smoke();
      if (smoke_result == WindowSmokeResult::Failure) {
        return SDL_APP_FAILURE;
      }
      if (smoke_result == WindowSmokeResult::Skip) {
        return SDL_APP_CONTINUE;
      }
    }

    int width = 0;
    int height = 0;
    if (!get_pixel_size(width, height)) {
      return SDL_APP_FAILURE;
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if ((flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) != 0) {
      resize_pending = true;
      return resize_to_pixels(0, 0) ? SDL_APP_CONTINUE : SDL_APP_FAILURE;
    }
    if (width <= 0 || height <= 0) {
      resize_pending = true;
      return resize_to_pixels(0, 0) ? SDL_APP_CONTINUE : SDL_APP_FAILURE;
    }
    if (resize_pending && !resize_to_pixels(width, height)) {
      return SDL_APP_FAILURE;
    }

    const FrameResult frame_result = render_frame();
    if (window_smoke) {
      SDL_Log("window smoke iteration %llu step %d frame %d", static_cast<unsigned long long>(frame_iterations),
        static_cast<int>(smoke_step), static_cast<int>(frame_result));
    }
    if (frame_result == FrameResult::Failed) {
      return SDL_APP_FAILURE;
    }
    if (window_smoke && smoke_step == WindowSmokeStep::Done && frame_result == FrameResult::Rendered) {
      return SDL_APP_SUCCESS;
    }
    return SDL_APP_CONTINUE;
  }

  SDL_AppResult handle_event(SDL_Event* event) {
    if (!event) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_AppEvent received a null event");
      return SDL_APP_FAILURE;
    }
    switch (event->type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      return SDL_APP_SUCCESS;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_HIDDEN:
      resize_pending = true;
      break;
    default:
      break;
    }
    return SDL_APP_CONTINUE;
  }

  void shutdown() {
    if (device_initialized) {
      destroy_handle(global_group, "global group");
      destroy_handle(pipeline, "pipeline");
      destroy_handle(shader, "shader");
      destroy_handle(index_buffer, "index buffer");
      destroy_handle(vertex_buffer, "vertex buffer");
      destroy_handle(global_uniform_buffer, "global uniform buffer");
      device_initialized = false;
    }
    if (device_init_attempted) {
      device.shutdown();
      device_init_attempted = false;
    }
    if (window) {
      SDL_DestroyWindow(window);
      window = nullptr;
    }
    if (vulkan_loader_loaded) {
      SDL_Vulkan_UnloadLibrary();
      vulkan_loader_loaded = false;
    }
    if (video_initialized) {
      SDL_QuitSubSystem(SDL_INIT_VIDEO);
      video_initialized = false;
    }
  }

private:
  bool parse_options(int argc, char* argv[]) {
    for (int index = 1; index < argc; ++index) {
      if (std::strcmp(argv[index], "--frames") == 0) {
        if (index + 1 >= argc) {
          SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "--frames requires a non-negative integer");
          return false;
        }
        const char* value = argv[++index];
        const char* end = value + std::strlen(value);
        uint64_t parsed = 0;
        const std::from_chars_result result = std::from_chars(value, end, parsed);
        if (value == end || result.ec != std::errc{} || result.ptr != end) {
          SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Invalid --frames value: %s", value);
          return false;
        }
        frame_limit = parsed;
      } else if (std::strcmp(argv[index], "--window-smoke") == 0) {
        window_smoke = true;
      } else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unknown option: %s", argv[index]);
        return false;
      }
    }
    return true;
  }

  bool create_resources() {
    const PncVertex vertices[] = {
      {{-0.75F, -0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
      {{0.75F, -0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 1.0F, 0.0F, 1.0F}},
      {{0.0F, 0.75F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F, 1.0F, 1.0F}},
    };
    const uint16_t indices[] = {0, 1, 2};
    QuadGlobalUniform global_uniform{};
    for (uint32_t index = 0; index < 4; ++index) {
      global_uniform.view_proj[index * 5] = 1.0F;
      global_uniform.light_vp[index * 5] = 1.0F;
    }

    vertex_buffer = device.create_buffer({sizeof(vertices), RUse::Vertex, false});
    if (!vertex_buffer) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(vertex) failed");
      return false;
    }
    index_buffer = device.create_buffer({sizeof(indices), RUse::Index, false});
    if (!index_buffer) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(index) failed");
      return false;
    }
    global_uniform_buffer = device.create_buffer({sizeof(global_uniform), RUse::Uniform, false});
    if (!global_uniform_buffer) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(global uniform) failed");
      return false;
    }

    if (!log_rerr("upload_buffer(vertex)", device.upload_buffer(vertex_buffer, 0, vertices, sizeof(vertices))) ||
      !log_rerr("upload_buffer(index)", device.upload_buffer(index_buffer, 0, indices, sizeof(indices))) ||
      !log_rerr("upload_buffer(global uniform)",
        device.upload_buffer(global_uniform_buffer, 0, &global_uniform, sizeof(global_uniform)))) {
      return false;
    }

    RHandle group_resources[] = {global_uniform_buffer};
    global_group = device.create_group(quad_shader::QUAD_GLOBAL_SET, group_resources, 1);
    if (!global_group) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_group(global) failed");
      return false;
    }

    const RShaderBlob shader_blob{QUAD_SPV, QUAD_SPV_SIZE, nullptr, 0, quad_shader::QUAD_VERTEX_ENTRY,
      quad_shader::QUAD_FRAGMENT_ENTRY};
    const RShaderLayout shader_layout = quad_shader::QUAD_LAYOUT;
    shader = device.create_shader(shader_blob, shader_layout);
    if (!shader) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_shader(quad) failed");
      return false;
    }
    pipeline = device.create_pipeline(make_quad_pipeline_desc(shader));
    if (!pipeline) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_pipeline(quad) failed");
      return false;
    }
    return true;
  }

  void destroy_handle(RHandle& handle, const char* name) {
    if (!handle) {
      return;
    }
    const RHandle destroyed = handle;
    handle = 0;
    if (!log_rerr(name, device.destroy(destroyed))) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Failed to destroy %s", name);
    }
  }

  bool get_pixel_size(int& width, int& height) const {
    if (!SDL_GetWindowSizeInPixels(window, &width, &height)) {
      return log_sdl_failure("SDL_GetWindowSizeInPixels");
    }
    return true;
  }

  bool resize_to_pixels(int width, int height) {
    const bool positive_size = width > 0 && height > 0;
    const uint32_t resize_width = positive_size ? static_cast<uint32_t>(width) : 0;
    const uint32_t resize_height = positive_size ? static_cast<uint32_t>(height) : 0;
    if (!log_rerr("VulkanDevice::resize", device.resize(resize_width, resize_height))) {
      return false;
    }
    resize_pending = !positive_size;
    return true;
  }

  FrameResult render_frame() {
    Cmd* cmd = device.acquire_cmd();
    if (!cmd) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "acquire_cmd failed");
      return FrameResult::Failed;
    }

    RHandle swapchain = 0;
    if (!device.acquire_swapchain(&swapchain)) {
      int width = 0;
      int height = 0;
      if (!get_pixel_size(width, height)) {
        return FrameResult::Failed;
      }
      if (!resize_to_pixels(width, height)) {
        return FrameResult::Failed;
      }
      return FrameResult::Skipped;
    }

    RPassDesc pass{};
    pass.color = swapchain;
    pass.depth = 0;
    pass.load_c = RLoad::Clear;
    pass.load_d = RLoad::DontCare;
    pass.store_c = RStore::Store;
    pass.store_d = RStore::Discard;
    pass.clear_c[0] = 0.02F;
    pass.clear_c[1] = 0.02F;
    pass.clear_c[2] = 0.04F;
    pass.clear_c[3] = 1.0F;
    pass.clear_d = 1.0F;

    cmd->begin_render_pass(pass);
    cmd->bind_pipeline(pipeline);
    cmd->bind_group(quad_shader::QUAD_GLOBAL_SET, global_group);
    cmd->bind_vertex(vertex_buffer);
    cmd->bind_index(index_buffer);
    cmd->draw_indexed(0, 3, 1);
    cmd->end_pass();
    if (!log_rerr("VulkanDevice::submit", device.submit(cmd))) {
      return FrameResult::Failed;
    }
    if (!log_rerr("VulkanDevice::present", device.present())) {
      return FrameResult::Failed;
    }
    return FrameResult::Rendered;
  }

  WindowSmokeResult advance_window_smoke() {
    SDL_Log("window smoke advance step %d", static_cast<int>(smoke_step));
    switch (smoke_step) {
    case WindowSmokeStep::Resize:
      if (!SDL_SetWindowSize(window, 640, 480)) {
        log_sdl_failure("window smoke resize");
        return WindowSmokeResult::Failure;
      }
      resize_pending = true;
      smoke_step = WindowSmokeStep::Minimize;
      return WindowSmokeResult::Render;

    case WindowSmokeStep::Minimize:
      if (!SDL_MinimizeWindow(window)) {
        SDL_Log("window smoke minimize unsupported: %s", SDL_GetError());
        resize_pending = true;
        smoke_step = WindowSmokeStep::Restore;
        return WindowSmokeResult::Render;
      }
      if (!SDL_SyncWindow(window)) {
        log_sdl_failure("window smoke minimize sync");
        return WindowSmokeResult::Failure;
      }
      resize_pending = true;
      smoke_step = WindowSmokeStep::Restore;
      return WindowSmokeResult::Render;

    case WindowSmokeStep::Restore:
      if (!SDL_RestoreWindow(window)) {
        SDL_Log("window smoke restore unsupported: %s", SDL_GetError());
      }
      if (!SDL_SetWindowSize(window, WINDOW_WIDTH, WINDOW_HEIGHT) || !SDL_SyncWindow(window)) {
        log_sdl_failure("window smoke restore resize");
        return WindowSmokeResult::Failure;
      }
      resize_pending = true;
      smoke_step = WindowSmokeStep::Hide;
      return WindowSmokeResult::Render;

    case WindowSmokeStep::Hide:
      if (!SDL_HideWindow(window)) {
        SDL_Log("window smoke hide unsupported: %s", SDL_GetError());
        resize_pending = true;
        smoke_step = WindowSmokeStep::Show;
        return WindowSmokeResult::Render;
      }
      if (!SDL_SyncWindow(window)) {
        log_sdl_failure("window smoke hide sync");
        return WindowSmokeResult::Failure;
      }
      resize_pending = true;
      smoke_step = WindowSmokeStep::Show;
      return WindowSmokeResult::Render;

    case WindowSmokeStep::Show:
      if (!SDL_ShowWindow(window)) {
        SDL_Log("window smoke show unsupported: %s", SDL_GetError());
        resize_pending = true;
        smoke_step = WindowSmokeStep::ZeroSize;
        return WindowSmokeResult::Render;
      }
      if (!SDL_SyncWindow(window)) {
        log_sdl_failure("window smoke show sync");
        return WindowSmokeResult::Failure;
      }
      resize_pending = true;
      smoke_step = WindowSmokeStep::ZeroSize;
      return WindowSmokeResult::Render;

    case WindowSmokeStep::ZeroSize:
      // SDL3 rejects SDL_SetWindowSize(0, 0), so suspend directly. The following acquisition must fail and recover.
      if (!log_rerr("window smoke resize(0, 0)", device.resize(0, 0))) {
        return WindowSmokeResult::Failure;
      }
      resize_pending = false;
      smoke_step = WindowSmokeStep::Recover;
      return WindowSmokeResult::Render;

    case WindowSmokeStep::Recover:
      if (!SDL_SetWindowSize(window, WINDOW_WIDTH, WINDOW_HEIGHT)) {
        log_sdl_failure("window smoke positive-size recovery");
        return WindowSmokeResult::Failure;
      }
      resize_pending = true;
      smoke_step = WindowSmokeStep::RapidResize;
      return WindowSmokeResult::Render;

    case WindowSmokeStep::RapidResize: {
      const int sizes[][2] = {{320, 240}, {1024, 768}, {333, 777}, {WINDOW_WIDTH, WINDOW_HEIGHT}};
      for (const auto& size : sizes) {
        if (!SDL_SetWindowSize(window, size[0], size[1]) || !SDL_SyncWindow(window)) {
          log_sdl_failure("window smoke rapid resize");
          return WindowSmokeResult::Failure;
        }
        int width = 0;
        int height = 0;
        if (!get_pixel_size(width, height) || width <= 0 || height <= 0) {
          SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "window smoke rapid resize produced a non-positive size");
          return WindowSmokeResult::Failure;
        }
      }
      // Deliberately leave the old swapchain in place so the next acquisition observes the changed surface.
      resize_pending = false;
      smoke_step = WindowSmokeStep::Done;
      return WindowSmokeResult::Render;
    }

    case WindowSmokeStep::Done:
      return WindowSmokeResult::Render;
    }
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Invalid window smoke step");
    return WindowSmokeResult::Failure;
  }

  VulkanDevice device;
  SDL_Window* window = nullptr;
  RHandle vertex_buffer = 0;
  RHandle index_buffer = 0;
  RHandle global_uniform_buffer = 0;
  RHandle global_group = 0;
  RHandle shader = 0;
  RHandle pipeline = 0;
  bool video_initialized = false;
  bool vulkan_loader_loaded = false;
  bool device_init_attempted = false;
  bool device_initialized = false;
  bool resize_pending = false;
  bool window_smoke = false;
  std::optional<uint64_t> frame_limit;
  uint64_t frame_iterations = 0;
  WindowSmokeStep smoke_step = WindowSmokeStep::Resize;
};
} // namespace

SDL_AppResult SDLCALL SDL_AppInit(void** appstate, int argc, char* argv[]) {
  auto* app = new (std::nothrow) SdlApplication();
  if (!app) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Failed to allocate SdlApplication");
    return SDL_APP_FAILURE;
  }
  *appstate = app;
  return app->initialize(argc, argv) ? SDL_APP_CONTINUE : SDL_APP_FAILURE;
}

SDL_AppResult SDLCALL SDL_AppIterate(void* appstate) {
  auto* app = static_cast<SdlApplication*>(appstate);
  if (!app) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_AppIterate received null appstate");
    return SDL_APP_FAILURE;
  }
  return app->iterate();
}

SDL_AppResult SDLCALL SDL_AppEvent(void* appstate, SDL_Event* event) {
  auto* app = static_cast<SdlApplication*>(appstate);
  if (!app) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_AppEvent received null appstate");
    return SDL_APP_FAILURE;
  }
  return app->handle_event(event);
}

void SDLCALL SDL_AppQuit(void* appstate, SDL_AppResult result) {
  (void)result;
  auto* app = static_cast<SdlApplication*>(appstate);
  if (app) {
    app->shutdown();
    delete app;
  }
}
