// Draws a RenderFrame with Metal: one pipeline, flat colours lit by one
// directional light, distance fog, the unit cube and the player capsule drawn
// instanced. The shaders are compiled from source when the renderer starts.
#pragma once

#import <Metal/Metal.h>

#include "cosmic_frontier/client/game_client.hpp"

@interface CFMetalRenderer : NSObject
- (instancetype)initWithDevice:(id<MTLDevice>)device
                   colorFormat:(MTLPixelFormat)color
                   depthFormat:(MTLPixelFormat)depth
                         error:(NSError**)error;
- (void)encodeFrame:(const cosmic_frontier::client::RenderFrame&)frame
               pass:(MTLRenderPassDescriptor*)pass
      commandBuffer:(id<MTLCommandBuffer>)commands;
@end
