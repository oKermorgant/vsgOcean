/* <editor-fold desc="MIT License">

Copyright(c) 2026 Olivier Kermorgant

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

</editor-fold> */

#include <vsgOcean/scene/CameraStreams.h>

#include <vsg/app/CommandGraph.h>
#include <vsg/app/Viewer.h>

#include <algorithm>
#include <cmath>

namespace vsgOcean
{
    CameraStreams::CameraStreams(const vsg::ref_ptr<Scene>& scene, vsg::ref_ptr<vsg::Device> device,
                                VkFormat colorFormat, VkFormat depthFormat) :
        scene_(scene),
        device_(std::move(device)),
        colorFormat_(colorFormat),
        depthFormat_(depthFormat)
    {
    }

    double CameraStreams::verticalFovDegrees(const CameraSensor& info) const
    {
        // the sensor fov is HORIZONTAL and in RADIANS (the SDF convention);
        // vsg::Perspective takes the VERTICAL fov in DEGREES
        const auto aspect{static_cast<double>(info.width) / static_cast<double>(info.height)};
        return vsg::degrees(2.0 * std::atan(std::tan(info.horizontalFov * 0.5) / aspect));
    }

    std::vector<vsg::ref_ptr<vsg::RenderGraph>> CameraStreams::claimNewRenderGraphs()
    {
        std::vector<vsg::ref_ptr<vsg::RenderGraph>> claimed(renderGraphs_.begin() + static_cast<std::ptrdiff_t>(claimed_),
                                                            renderGraphs_.end());
        claimed_ = renderGraphs_.size();
        return claimed;
    }

    bool CameraStreams::sync()
    {
        if (!scene_) return false;
        const auto discovered = scene_->cameras();
        if (discovered.size() == streams_.size()) return false;

        // one pipeline per NEW camera, with the intrinsics its model declares.
        // The discovery is RE-SORTED at every call (it follows the model-tree
        // order), so growth matches by MOUNT FRAME NAME, never by index - the
        // models attach in any order and a late model must extend, not re-slice,
        // the stream set
        for (const auto& info : discovered)
        {
            const auto seen = std::find_if(streams_.begin(), streams_.end(),
                                           [&info](const Stream& stream) { return stream.info.frameName == info.frameName; });
            if (seen != streams_.end()) continue;
            const VkExtent2D extent{info.width, info.height};
            auto camera = vsg::Camera::create(vsg::Perspective::create(verticalFovDegrees(info), 
                                                                       static_cast<double>(info.width) / static_cast<double>(info.height),
                                                                       info.nearClip, info.farClip),
                                              vsg::LookAt::create(vsg::dvec3(0.0, 0.0, 0.0), vsg::dvec3(0.0, 1.0, 0.0), vsg::dvec3(0.0, 0.0, 1.0)),
                                              vsg::ViewportState::create(extent));
            Stream stream{info, RenderPipeline::create(scene_, device_, camera, extent, colorFormat_, depthFormat_)};
            // the graphs of this camera's pipeline: scene, surface, composite -
            // the order they need in the command graph
            for (const auto& graph : {stream.pipeline->sceneRenderGraph(), stream.pipeline->surfaceRenderGraph(),
                                      stream.pipeline->compositeRenderGraph()})
                renderGraphs_.push_back(graph);
            streams_.push_back(std::move(stream));
        }
        return true;
    }

    bool CameraStreams::sync(vsg::Viewer& viewer, vsg::CommandGraph& commandGraph)
    {
        const auto grew{sync()};
        if (!grew) return false;

        for (const auto& graph : claimNewRenderGraphs())
            commandGraph.children.insert(commandGraph.children.end() - 1, graph);
        if (!viewer.compile()) vsg::warn("vsgOcean::CameraStreams::sync - the recompile with the camera pipelines failed");
        return true;
    }

    void CameraStreams::update()
    {
        for (auto& stream : streams_)
        {
            // ride the declared mount frame: eye at the frame's origin,
            // looking ahead along its +X, up along its +Z (the whole basis -
            // a frame up left at the world's Z would level the view to the
            // horizon and every roll or tilt of the host would show up as an
            // apparent roll offset; the 8 m look-ahead is the one assumption
            // of a vehicle camera view). X and Z of a frame are orthogonal, so
            // the basis never degenerates, whatever the mount pitches to
            if (vsg::dmat4 world; scene_->frameWorldPose(stream.info.frameName, world))
            {
                const auto lookAt = stream.pipeline->camera()->viewMatrix.cast<vsg::LookAt>();
                const auto position = world * vsg::dvec3(0.0, 0.0, 0.0);
                const auto ahead = vsg::normalize(world * vsg::dvec3(1.0, 0.0, 0.0) - position);
                lookAt->up = vsg::normalize(world * vsg::dvec3(0.0, 0.0, 1.0) - position);
                lookAt->eye = position;
                lookAt->center = position + ahead * lookAhead;
            }

            // the refresh is cheap and keeps the state current, so an enabled
            // camera is right on its first rendered frame
            stream.pipeline->update(scene_, stream.pipeline->camera());
        }
    }

    void CameraStreams::setOnlyEnabled(int index)
    {
        for (size_t i = 0; i < streams_.size(); ++i)
            streams_[i].pipeline->setEnabled(index >= 0 && static_cast<size_t>(index) == i);
    }

    std::vector<std::pair<std::string, vsg::ref_ptr<vsg::ImageView>>> CameraStreams::views() const
    {
        std::vector<std::pair<std::string, vsg::ref_ptr<vsg::ImageView>>> views;
        views.reserve(streams_.size());
        for (const auto& stream : streams_) views.emplace_back(stream.info.frameName, stream.pipeline->outputView());
        return views;
    }

    bool CameraStreams::capture(const std::string& frameName, RenderPipeline::Capture& image) const
    {
        for (const auto& stream : streams_)
        {
            if (stream.info.frameName != frameName) continue;
            return stream.pipeline->capture(image);
        }
        return false;
    }

    int CameraStreams::submitReadback(const std::string& frameName)
    {
        for (auto& stream : streams_)
        {
            if (stream.info.frameName != frameName) continue;
            return stream.pipeline->submitReadback();
        }
        return -1;
    }

    bool CameraStreams::readback(const std::string& frameName, int slot, RenderPipeline::Capture& image)
    {
        for (auto& stream : streams_)
        {
            if (stream.info.frameName != frameName) continue;
            return stream.pipeline->readback(slot, image);
        }
        return false;
    }
}
