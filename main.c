#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <cglm/cglm.h>

#define SDL_MAIN_USE_CALLBACKS
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define COUNTOF(a) (sizeof(a) / sizeof((a)[0]))

#define WIDTH 1280
#define HEIGHT 720

#define DEPTH_TEXTURE_FORMAT SDL_GPU_TEXTUREFORMAT_D16_UNORM

typedef struct BufferData {
  SDL_GPUBuffer *buffer;
  SDL_GPUTexture *texture;
  SDL_GPUIndexElementSize index_element_size;
  uint32_t index_count;
  uint32_t index_offset;
  uint32_t position_offset;
  uint32_t normal_offset;
  uint32_t texcoord_offset;
} BufferData;

static SDL_Window *window;
static SDL_GPUDevice *device;
static SDL_GPUGraphicsPipeline *graphics_pipeline;
static SDL_GPUTexture *depth_texture;
static SDL_GPUSampler *sampler;

static BufferData buffer_data;

SDL_AppResult SDL_AppInit(void **appstate, int argc, char **argv) {
  window = SDL_CreateWindow("gltf_viewer", WIDTH, HEIGHT, 0);
  device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, NULL);
  SDL_ClaimWindowForGPUDevice(device, window);

  SDL_GPUSamplerCreateInfo sampler_info = {
      .min_filter = SDL_GPU_FILTER_LINEAR,
      .mag_filter = SDL_GPU_FILTER_LINEAR,
  };
  sampler = SDL_CreateGPUSampler(device, &sampler_info);

  const char *path = "wooden_table.glb";
  if (argc > 1)
    path = argv[1];

  cgltf_options options = {0};
  cgltf_data *gltf = NULL;

  cgltf_result result = cgltf_parse_file(&options, path, &gltf);
  assert(result == cgltf_result_success);
  result = cgltf_load_buffers(&options, gltf, path);
  assert(result == cgltf_result_success);

  cgltf_mesh *mesh = &gltf->meshes[0];
  cgltf_primitive *primitive = &mesh->primitives[0];

  cgltf_material *material = primitive->material;
  assert(material->has_pbr_metallic_roughness);
  cgltf_texture *texture =
      material->pbr_metallic_roughness.base_color_texture.texture;
  cgltf_buffer_view *image_buffer_view = texture->image->buffer_view;
  int width, height, channels;
  uint8_t *image = stbi_load_from_memory(
      cgltf_buffer_view_data(image_buffer_view), image_buffer_view->size,
      &width, &height, &channels, 4);
  assert(image);
  int image_size = width * height * 4;

  SDL_GPUTextureCreateInfo texture_info = {
      .type = SDL_GPU_TEXTURETYPE_2D,
      .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
      .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
      .width = width,
      .height = height,
      .layer_count_or_depth = 1,
      .num_levels = 1,
  };
  buffer_data.texture = SDL_CreateGPUTexture(device, &texture_info);

  cgltf_accessor *index_accessor = primitive->indices;
  switch (index_accessor->component_type) {
  case cgltf_component_type_r_16u:
    buffer_data.index_element_size = SDL_GPU_INDEXELEMENTSIZE_16BIT;
    break;
  case cgltf_component_type_r_32u:
    buffer_data.index_element_size = SDL_GPU_INDEXELEMENTSIZE_32BIT;
    break;
  default:
    assert(!"unimplemented");
    break;
  }

  cgltf_accessor *position_accessor = NULL;
  cgltf_accessor *normal_accessor = NULL;
  cgltf_accessor *texcoord_accessor = NULL;

  for (int i = 0; i < primitive->attributes_count; ++i) {
    cgltf_attribute *attribute = &primitive->attributes[i];
    switch (attribute->type) {
    case cgltf_attribute_type_position:
      position_accessor = attribute->data;
      break;
    case cgltf_attribute_type_normal:
      normal_accessor = attribute->data;
      break;
    case cgltf_attribute_type_texcoord:
      texcoord_accessor = attribute->data;
      break;
    default:
      break;
    }
  }

  assert(position_accessor);
  assert(position_accessor->type == cgltf_type_vec3);
  assert(position_accessor->component_type == cgltf_component_type_r_32f);

  assert(normal_accessor);
  assert(normal_accessor->type == cgltf_type_vec3);
  assert(normal_accessor->component_type == cgltf_component_type_r_32f);

  assert(texcoord_accessor);
  assert(texcoord_accessor->type == cgltf_type_vec2);
  assert(texcoord_accessor->component_type == cgltf_component_type_r_32f);

  buffer_data.index_count = index_accessor->count;
  buffer_data.index_offset =
      index_accessor->buffer_view->offset + index_accessor->offset;
  buffer_data.position_offset =
      position_accessor->buffer_view->offset + position_accessor->offset;
  buffer_data.normal_offset =
      normal_accessor->buffer_view->offset + normal_accessor->offset;
  buffer_data.texcoord_offset =
      texcoord_accessor->buffer_view->offset + texcoord_accessor->offset;

  cgltf_buffer *buffer = &gltf->buffers[0];

  SDL_GPUBufferCreateInfo buffer_info = {
      .usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_INDEX,
      .size = buffer->size,
  };
  buffer_data.buffer = SDL_CreateGPUBuffer(device, &buffer_info);

  SDL_GPUTransferBufferCreateInfo transfer_buffer_info = {
      .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
      .size = buffer->size + image_size,
  };
  SDL_GPUTransferBuffer *transfer_buffer =
      SDL_CreateGPUTransferBuffer(device, &transfer_buffer_info);

  uint8_t *mapped = SDL_MapGPUTransferBuffer(device, transfer_buffer, false);
  memcpy(mapped, buffer->data, buffer->size);
  memcpy(mapped + buffer->size, image, image_size);
  SDL_UnmapGPUTransferBuffer(device, transfer_buffer);

  stbi_image_free(image);

  SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
  SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(command_buffer);

  SDL_GPUTransferBufferLocation transfer_buffer_location = {
      .transfer_buffer = transfer_buffer,
      .offset = 0,
  };
  SDL_GPUBufferRegion buffer_region = {
      .buffer = buffer_data.buffer,
      .size = buffer->size,
  };
  SDL_UploadToGPUBuffer(copy_pass, &transfer_buffer_location, &buffer_region,
                        false);

  SDL_GPUTextureTransferInfo texture_transfer_info = {
      .transfer_buffer = transfer_buffer,
      .offset = buffer->size,
      .pixels_per_row = width,
      .rows_per_layer = height,
  };
  SDL_GPUTextureRegion texture_region = {
      .texture = buffer_data.texture,
      .w = width,
      .h = height,
      .d = 1,
  };
  SDL_UploadToGPUTexture(copy_pass, &texture_transfer_info, &texture_region,
                         false);

  SDL_EndGPUCopyPass(copy_pass);
  SDL_SubmitGPUCommandBuffer(command_buffer);

  SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
  cgltf_free(gltf);

  size_t vertex_shader_size;
  void *vertex_shader_data =
      SDL_LoadFile("shader.vert.spv", &vertex_shader_size);
  assert(vertex_shader_data);

  size_t fragment_shader_size;
  void *fragment_shader_data =
      SDL_LoadFile("shader.frag.spv", &fragment_shader_size);
  assert(fragment_shader_data);

  SDL_GPUShaderCreateInfo vertex_shader_info = {
      .code_size = vertex_shader_size,
      .code = vertex_shader_data,
      .entrypoint = "main",
      .format = SDL_GPU_SHADERFORMAT_SPIRV,
      .stage = SDL_GPU_SHADERSTAGE_VERTEX,
      .num_uniform_buffers = 1,
  };
  SDL_GPUShader *vertex_shader =
      SDL_CreateGPUShader(device, &vertex_shader_info);

  SDL_GPUShaderCreateInfo fragment_shader_info = {
      .code_size = fragment_shader_size,
      .code = fragment_shader_data,
      .entrypoint = "main",
      .format = SDL_GPU_SHADERFORMAT_SPIRV,
      .stage = SDL_GPU_SHADERSTAGE_FRAGMENT,
      .num_samplers = 1,
  };
  SDL_GPUShader *fragment_shader =
      SDL_CreateGPUShader(device, &fragment_shader_info);

  SDL_GPUVertexAttribute vertex_attributes[] = {
      {
          .location = 0,
          .buffer_slot = 0,
          .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
      },
      {
          .location = 1,
          .buffer_slot = 1,
          .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
      },
      {
          .location = 2,
          .buffer_slot = 2,
          .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
      },
  };

  SDL_GPUVertexBufferDescription vertex_buffer_descriptions[] = {
      {
          .slot = 0,
          .pitch = sizeof(vec3),
          .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
      },
      {
          .slot = 1,
          .pitch = sizeof(vec3),
          .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
      },
      {
          .slot = 2,
          .pitch = sizeof(vec2),
          .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
      },
  };

  SDL_GPUVertexInputState vertex_input_state = {
      .vertex_buffer_descriptions = vertex_buffer_descriptions,
      .num_vertex_buffers = COUNTOF(vertex_buffer_descriptions),
      .vertex_attributes = vertex_attributes,
      .num_vertex_attributes = COUNTOF(vertex_attributes),
  };

  SDL_GPUDepthStencilState depth_stencil_state = {
      .compare_op = SDL_GPU_COMPAREOP_LESS,
      .enable_depth_test = true,
      .enable_depth_write = true,
  };

  SDL_GPUColorTargetBlendState blend_state = {
      .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
      .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
      .color_blend_op = SDL_GPU_BLENDOP_ADD,
      .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
      .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
      .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
      .enable_blend = true,
  };
  SDL_GPUColorTargetDescription color_target_description = {
      .format = SDL_GetGPUSwapchainTextureFormat(device, window),
      .blend_state = blend_state,
  };

  SDL_GPUGraphicsPipelineTargetInfo target_info = {
      .color_target_descriptions = &color_target_description,
      .num_color_targets = 1,
      .depth_stencil_format = DEPTH_TEXTURE_FORMAT,
      .has_depth_stencil_target = true,
  };

  SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {
      .vertex_shader = vertex_shader,
      .fragment_shader = fragment_shader,
      .vertex_input_state = vertex_input_state,
      .rasterizer_state = {.cull_mode = SDL_GPU_CULLMODE_BACK},
      .depth_stencil_state = depth_stencil_state,
      .target_info = target_info,
  };
  graphics_pipeline = SDL_CreateGPUGraphicsPipeline(device, &pipeline_info);

  SDL_ReleaseGPUShader(device, vertex_shader);
  SDL_ReleaseGPUShader(device, fragment_shader);
  SDL_free(vertex_shader_data);
  SDL_free(fragment_shader_data);

  SDL_GPUTextureCreateInfo depth_texture_info = {
      .type = SDL_GPU_TEXTURETYPE_2D,
      .format = DEPTH_TEXTURE_FORMAT,
      .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET,
      .width = WIDTH,
      .height = HEIGHT,
      .layer_count_or_depth = 1,
      .num_levels = 1,
  };
  depth_texture = SDL_CreateGPUTexture(device, &depth_texture_info);

  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *appstate) {
  SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);

  SDL_GPUTexture *swapchain_texture;
  SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window,
                                        &swapchain_texture, NULL, NULL);
  if (!swapchain_texture) {
    SDL_SubmitGPUCommandBuffer(command_buffer);
    return SDL_APP_CONTINUE;
  }

  float time = SDL_GetTicks() / 1000.f;

  vec3 eye = {2, 1, 0};
  vec3 center = GLM_VEC3_ZERO_INIT;
  vec3 position = {0, -0.3, 0};
  mat4 model, view, proj, mvp;

  glm_mat4_identity(model);
  glm_translate(model, position);
  glm_rotate(model, time, GLM_YUP);

  glm_mat4_identity(view);
  glm_lookat(eye, center, GLM_YUP, view);

  float aspect = (float)WIDTH / HEIGHT;
  glm_perspective(glm_rad(45), aspect, 0.1, 100, proj);

  glm_mul(proj, view, mvp);
  glm_mul(mvp, model, mvp);

  mat4 uniforms[2];
  glm_mat4_copy(mvp, uniforms[0]);
  glm_mat4_copy(model, uniforms[1]);

  SDL_PushGPUVertexUniformData(command_buffer, 0, &uniforms, sizeof(uniforms));

  SDL_GPUColorTargetInfo color_target_info = {
      .texture = swapchain_texture,
      .clear_color = {0.4, 0.4, 0.4, 1},
      .load_op = SDL_GPU_LOADOP_CLEAR,
  };

  SDL_GPUDepthStencilTargetInfo depth_stencil_info = {
      .texture = depth_texture,
      .clear_depth = 1,
      .load_op = SDL_GPU_LOADOP_CLEAR,
      .store_op = SDL_GPU_STOREOP_DONT_CARE,
      .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
      .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
      .cycle = true,
  };

  SDL_GPURenderPass *render_pass = SDL_BeginGPURenderPass(
      command_buffer, &color_target_info, 1, &depth_stencil_info);

  SDL_BindGPUGraphicsPipeline(render_pass, graphics_pipeline);

  SDL_GPUTextureSamplerBinding texture_sampler_binding = {
      .texture = buffer_data.texture,
      .sampler = sampler,
  };
  SDL_BindGPUFragmentSamplers(render_pass, 0, &texture_sampler_binding, 1);

  SDL_GPUBufferBinding index_binding = {
      .buffer = buffer_data.buffer,
      .offset = buffer_data.index_offset,
  };
  SDL_BindGPUIndexBuffer(render_pass, &index_binding,
                         buffer_data.index_element_size);

  SDL_GPUBufferBinding vertex_bindings[] = {
      {.buffer = buffer_data.buffer, .offset = buffer_data.position_offset},
      {.buffer = buffer_data.buffer, .offset = buffer_data.normal_offset},
      {.buffer = buffer_data.buffer, .offset = buffer_data.texcoord_offset},
  };

  SDL_BindGPUVertexBuffers(render_pass, 0, vertex_bindings,
                           COUNTOF(vertex_bindings));

  SDL_DrawGPUIndexedPrimitives(render_pass, buffer_data.index_count, 1, 0, 0,
                               0);

  SDL_EndGPURenderPass(render_pass);

  SDL_SubmitGPUCommandBuffer(command_buffer);

  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event) {
  switch (event->type) {
  case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    return SDL_APP_SUCCESS;
  }

  return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *appstate, SDL_AppResult result) {
  SDL_ReleaseGPUBuffer(device, buffer_data.buffer);
  SDL_ReleaseGPUTexture(device, buffer_data.texture);
  SDL_ReleaseGPUSampler(device, sampler);
  SDL_ReleaseGPUTexture(device, depth_texture);
  SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
  SDL_DestroyGPUDevice(device);
  SDL_DestroyWindow(window);
}
