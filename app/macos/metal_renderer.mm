#import "metal_renderer.h"

#include <cstring>
#include <vector>

namespace cfc = cosmic_frontier::client;

namespace {

const char* kShaderSource = R"(
#include <metal_stdlib>
using namespace metal;

struct VIn { float3 pos [[attribute(0)]]; float3 normal [[attribute(1)]]; };
struct Inst { float4x4 model; float4 color; };
struct Uni { float4x4 view_proj; float4 light_dir; float4 eye; float4 fog; };
struct VOut { float4 pos [[position]]; float3 normal; float3 world; float4 color; };

vertex VOut vs_main(VIn v [[stage_in]], constant Inst* inst [[buffer(1)]], constant Uni& u [[buffer(2)]],
                    uint iid [[instance_id]]) {
  Inst i = inst[iid];
  float4 w = i.model * float4(v.pos, 1.0);
  VOut o;
  o.pos = u.view_proj * w;
  o.world = w.xyz;
  o.normal = (i.model * float4(v.normal, 0.0)).xyz;
  o.color = i.color;
  return o;
}

fragment float4 fs_main(VOut in [[stage_in]], constant Uni& u [[buffer(2)]]) {
  float3 n = normalize(in.normal);
  float diffuse = max(dot(n, -u.light_dir.xyz), 0.0);
  float3 c = in.color.rgb * (0.32 + 0.68 * diffuse);
  float d = distance(in.world, u.eye.xyz);
  float f = 1.0 - exp(-d * u.fog.w);
  return float4(mix(c, u.fog.rgb, f), 1.0);
}
)";

// The shader's structs, byte for byte.
struct GpuInstance {
  float model[16];
  float color[4];
};
struct GpuUniforms {
  float view_proj[16];
  float light_dir[4];
  float eye[4];
  float fog[4];
};
static_assert(sizeof(GpuInstance) == 80, "matches the shader's Inst");
static_assert(sizeof(GpuUniforms) == 112, "matches the shader's Uni");

}  // namespace

@implementation CFMetalRenderer {
  id<MTLDevice> _device;
  id<MTLRenderPipelineState> _pipeline;
  id<MTLDepthStencilState> _depth;
  id<MTLBuffer> _cubeVertices;
  id<MTLBuffer> _cubeIndices;
  NSUInteger _cubeIndexCount;
  id<MTLBuffer> _capsuleVertices;
  id<MTLBuffer> _capsuleIndices;
  NSUInteger _capsuleIndexCount;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device
                   colorFormat:(MTLPixelFormat)color
                   depthFormat:(MTLPixelFormat)depth
                         error:(NSError**)error {
  self = [super init];
  if (!self) return nil;
  _device = device;
  id<MTLLibrary> library = [device newLibraryWithSource:[NSString stringWithUTF8String:kShaderSource]
                                                options:nil
                                                  error:error];
  if (!library) return nil;

  MTLVertexDescriptor* vertices = [MTLVertexDescriptor vertexDescriptor];
  vertices.attributes[0].format = MTLVertexFormatFloat3;
  vertices.attributes[0].offset = 0;
  vertices.attributes[0].bufferIndex = 0;
  vertices.attributes[1].format = MTLVertexFormatFloat3;
  vertices.attributes[1].offset = 12;
  vertices.attributes[1].bufferIndex = 0;
  vertices.layouts[0].stride = 24;

  MTLRenderPipelineDescriptor* pd = [[MTLRenderPipelineDescriptor alloc] init];
  pd.vertexFunction = [library newFunctionWithName:@"vs_main"];
  pd.fragmentFunction = [library newFunctionWithName:@"fs_main"];
  pd.vertexDescriptor = vertices;
  pd.colorAttachments[0].pixelFormat = color;
  pd.depthAttachmentPixelFormat = depth;
  _pipeline = [device newRenderPipelineStateWithDescriptor:pd error:error];
  if (!_pipeline) return nil;

  MTLDepthStencilDescriptor* dd = [[MTLDepthStencilDescriptor alloc] init];
  dd.depthCompareFunction = MTLCompareFunctionLess;
  dd.depthWriteEnabled = YES;
  _depth = [device newDepthStencilStateWithDescriptor:dd];

  const cfc::Mesh cube = cfc::cube_mesh();
  _cubeVertices = [device newBufferWithBytes:cube.vertices.data()
                                      length:cube.vertices.size() * sizeof(float)
                                     options:MTLResourceStorageModeShared];
  _cubeIndices = [device newBufferWithBytes:cube.indices.data()
                                     length:cube.indices.size() * sizeof(std::uint16_t)
                                    options:MTLResourceStorageModeShared];
  _cubeIndexCount = cube.indices.size();
  const cfc::Mesh capsule = cfc::capsule_mesh();
  _capsuleVertices = [device newBufferWithBytes:capsule.vertices.data()
                                         length:capsule.vertices.size() * sizeof(float)
                                        options:MTLResourceStorageModeShared];
  _capsuleIndices = [device newBufferWithBytes:capsule.indices.data()
                                        length:capsule.indices.size() * sizeof(std::uint16_t)
                                       options:MTLResourceStorageModeShared];
  _capsuleIndexCount = capsule.indices.size();
  return self;
}

- (void)draw:(const std::vector<cfc::Instance>&)instances
      vertices:(id<MTLBuffer>)vertexBuffer
       indices:(id<MTLBuffer>)indexBuffer
    indexCount:(NSUInteger)indexCount
       encoder:(id<MTLRenderCommandEncoder>)encoder {
  if (instances.empty()) return;
  std::vector<GpuInstance> gpu(instances.size());
  for (std::size_t i = 0; i < instances.size(); ++i) {
    std::memcpy(gpu[i].model, instances[i].model.m.data(), sizeof gpu[i].model);
    std::memcpy(gpu[i].color, instances[i].color.data(), sizeof gpu[i].color);
  }
  id<MTLBuffer> instanceBuffer = [_device newBufferWithBytes:gpu.data()
                                                      length:gpu.size() * sizeof(GpuInstance)
                                                     options:MTLResourceStorageModeShared];
  [encoder setVertexBuffer:vertexBuffer offset:0 atIndex:0];
  [encoder setVertexBuffer:instanceBuffer offset:0 atIndex:1];
  [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                      indexCount:indexCount
                       indexType:MTLIndexTypeUInt16
                     indexBuffer:indexBuffer
               indexBufferOffset:0
                   instanceCount:instances.size()];
}

- (void)encodeFrame:(const cfc::RenderFrame&)frame
               pass:(MTLRenderPassDescriptor*)pass
      commandBuffer:(id<MTLCommandBuffer>)commands {
  pass.colorAttachments[0].loadAction = MTLLoadActionClear;
  pass.colorAttachments[0].clearColor = MTLClearColorMake(frame.sky[0], frame.sky[1], frame.sky[2], 1.0);
  pass.depthAttachment.loadAction = MTLLoadActionClear;
  pass.depthAttachment.storeAction = MTLStoreActionDontCare;
  pass.depthAttachment.clearDepth = 1.0;

  GpuUniforms u{};
  std::memcpy(u.view_proj, frame.view_proj.m.data(), sizeof u.view_proj);
  for (int i = 0; i < 3; ++i) {
    u.light_dir[i] = frame.light_dir[static_cast<std::size_t>(i)];
    u.eye[i] = frame.eye[static_cast<std::size_t>(i)];
    u.fog[i] = frame.sky[static_cast<std::size_t>(i)];
  }
  u.fog[3] = frame.fog_density;

  id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
  [encoder setRenderPipelineState:_pipeline];
  [encoder setDepthStencilState:_depth];
  [encoder setCullMode:MTLCullModeNone];
  [encoder setVertexBytes:&u length:sizeof u atIndex:2];
  [encoder setFragmentBytes:&u length:sizeof u atIndex:2];
  [self draw:frame.boxes vertices:_cubeVertices indices:_cubeIndices indexCount:_cubeIndexCount encoder:encoder];
  [self draw:frame.capsules
        vertices:_capsuleVertices
         indices:_capsuleIndices
      indexCount:_capsuleIndexCount
         encoder:encoder];
  [encoder endEncoding];
}

@end
