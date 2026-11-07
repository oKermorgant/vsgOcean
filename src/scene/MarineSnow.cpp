/* <editor-fold desc="MIT License">

Copyright (c) 2026 Olivier Kermorgant

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to copy, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

</editor-fold> */

#include <vsgOcean/scene/MarineSnow.h>

#include <vsg/commands/Draw.h>
#include <vsg/state/ColorBlendState.h>
#include <vsg/state/DepthStencilState.h>
#include <vsg/state/DescriptorSet.h>
#include <vsg/state/GraphicsPipeline.h>
#include <vsg/state/InputAssemblyState.h>
#include <vsg/state/MultisampleState.h>
#include <vsg/state/RasterizationState.h>
#include <vsg/state/VertexInputState.h>
#include <vsg/vk/Device.h>

#include <algorithm>
#include <cmath>
#include <random>

#include "snow_vert.h"
#include "snow_frag.h"

namespace vsgOcean
{
    MarineSnow::MarineSnow(uint32_t particles, float box) :
        box_(box),
        particles_(particles)
    {
        // the particle base positions: random points of a unit cube, seeded so the
        // field is reproducible; w carries the per-particle random seed (the flake
        // radius comes from it in-shader)
        auto bases = vsg::vec4Array::create(particles);
        {
            std::mt19937 generator(42);
            std::uniform_real_distribution<float> unit(0.0f, 1.0f);
            for (uint32_t i = 0; i < particles; ++i)
            {
                (*bases)[i] = vsg::vec4(unit(generator), unit(generator), unit(generator), unit(generator));
            }
        }
        bases->properties.dataVariance = vsg::STATIC_DATA;

        uniform_ = vsg::vec4Array::create(6 + 1 + MaxLampLights * 4);
        uniform_->properties.dataVariance = vsg::DYNAMIC_DATA;

        vsg::DescriptorSetLayoutBindings snowBindings{
            {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
        auto snowLayout = vsg::DescriptorSetLayout::create(snowBindings);

        // the camera state (projection + modelview) comes through the push
        // constants, provided by the vsg record traversal - one snow field renders
        // from any number of cameras
        vsg::PushConstantRanges pushConstantRanges{{VK_SHADER_STAGE_VERTEX_BIT, 0, 2 * sizeof(vsg::mat4)}};

        // the flakes are camera-facing quads with no vertex input: the vertex
        // shader pulls the base positions from the storage buffer, two triangles
        // (six vertices) per particle
        auto depthStencil = vsg::DepthStencilState::create();
        depthStencil->depthTestEnable = VK_TRUE;
        // the flakes WRITE depth: the underwater composite derives every pixel's
        // water transport from the depth buffer, and a flake that does not write
        // it is transported over the path to whatever sits BEHIND it - near flakes
        // veiled as if at the wreck's distance, and crushed into the water colour
        // as the water gets murkier (the snow disappeared with the Jerlov type).
        // With their own depth the flakes carry their true near path: crisp, lit
        // specks against the veil, fading only as they actually recede. The
        // background through a sub-millimetre fleck is transported over the
        // flake's path instead - one bright two-pixel hole, lost in the speck
        depthStencil->depthWriteEnable = VK_TRUE;
        depthStencil->depthCompareOp = VK_COMPARE_OP_GREATER; // vsg's reversed depth convention

        auto rasterization = vsg::RasterizationState::create();
        rasterization->cullMode = VK_CULL_MODE_NONE;

        auto blend = vsg::ColorBlendState::create();
        blend->configureAttachments(true);

        vsg::GraphicsPipelineStates pipelineStates{
            vsg::VertexInputState::create(),
            vsg::InputAssemblyState::create(),
            rasterization,
            vsg::MultisampleState::create(),
            blend,
            depthStencil};

        auto pipelineLayout = vsg::PipelineLayout::create(vsg::DescriptorSetLayouts{snowLayout}, pushConstantRanges);

        auto shaders = vsg::ShaderStages{
            vsg::ShaderStage::create(VK_SHADER_STAGE_VERTEX_BIT, "main", snow_vert),
            vsg::ShaderStage::create(VK_SHADER_STAGE_FRAGMENT_BIT, "main", snow_frag)};

        auto pipeline = vsg::GraphicsPipeline::create(pipelineLayout, shaders, pipelineStates);

        auto snowDescriptor = vsg::DescriptorBuffer::create(vsg::DataList{uniform_}, 0, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        auto particleDescriptor = vsg::DescriptorBuffer::create(vsg::DataList{bases}, 1, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
        auto snowSet = vsg::DescriptorSet::create(snowLayout, vsg::Descriptors{snowDescriptor, particleDescriptor});

        auto stateGroup = vsg::StateGroup::create();
        stateGroup->add(vsg::BindGraphicsPipeline::create(pipeline));
        stateGroup->add(vsg::BindDescriptorSet::create(VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, snowSet));

        auto drawCommands = vsg::Commands::create();
        draw_ = vsg::Draw::create(6 * particles, 1, 0, 0);
        drawCommands->addChild(draw_);
        stateGroup->addChild(drawCommands);

        addChild(stateGroup);
    }

    void MarineSnow::update(const Environment& environment, double t, const std::vector<LampLight>& lamps)
    {
        const auto attenuation = environment.underwaterAttenuation();
        const auto meanAttenuation = (attenuation.x + attenuation.y + attenuation.z) / 3.0f;

        // the snow density the user sets is at the OCEANIC reference: the
        // water's scattering coefficient IS its suspended particle load, so the
        // visible flake count follows it - a coastal water shows an actual
        // blizzard (the backscatter real ROV cameras fight), a clear oceanic
        // one the sparse deep snow. The square root tames the ~150x span of b
        // across the Jerlov types into a ~12x count span, saturating at the pool
        constexpr auto oceanicLoad = 0.0327f; // oceanic I: the mean of b's channels
        const auto& scattering = environment.underwaterScattering();
        const auto load = std::sqrt((scattering.x + scattering.y + scattering.z) / (3.0f * oceanicLoad));
        const auto density = environment.marineSnowDensity() * load;

        // the visible flake count follows the density directly: 1.0 density
        // unit is the unit field (4096 flakes). The pool is a shuffled random
        // set, so the first count particles are an unbiased subset, stable and
        // monotone as the density changes - and the vertex work follows the
        // density instead of always covering the whole pool
        const auto visible = static_cast<uint32_t>(std::min(particles_,
            static_cast<uint32_t>(std::lround(std::max(density, 0.0) * 4096.0))));
        draw_->vertexCount = 6 * visible;
        (*uniform_)[0] = vsg::vec4(static_cast<float>(t), visible > 0 ? 1.0f : 0.0f, box_,
                                   static_cast<float>(environment.cloudiness() / 8.0));
        (*uniform_)[1] = vsg::vec4(environment.waterCurrent(), static_cast<float>(environment.seaLevel()));
        (*uniform_)[2] = vsg::vec4(environment.sunDirection(), 0.0f);
        (*uniform_)[3] = vsg::vec4(environment.underwaterColor(), meanAttenuation);
        (*uniform_)[4] = vsg::vec4(attenuation, 0.0f);
        (*uniform_)[5] = vsg::vec4(attenuation.x / 3.0f, attenuation.y / 3.0f, attenuation.z / 3.0f, 0.0f); // the horizontal beam

        packLampLights(lamps, environment.underwaterScattering(), *uniform_, 6);

        uniform_->dirty();
    }
}
