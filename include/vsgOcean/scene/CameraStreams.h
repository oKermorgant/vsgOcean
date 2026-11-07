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

#pragma once

#include <vsgOcean/scene/RenderPipeline.h>

#include <string>
#include <utility>
#include <vector>

namespace vsgOcean
{
    /// The render side of the cameras the models declare (see CameraSensor and
    /// Scene::cameras): one offscreen RenderPipeline per discovered camera,
    /// built with the intrinsics the model declares, RIDING the camera's mount
    /// frame every frame.
    ///
    /// The applications consuming a scene stay thin: sync() grows the set (the
    /// models may attach at any time - spawned robots, late-loaded SDFs),
    /// update() rides the mounts and refreshes the pipelines, renderGraphs()
    /// feeds the command graph, and views() feeds a GUI preview panel. The
    /// discovery itself (which cameras exist, their mount and intrinsics)
    /// stays model data - aggregated by Scene::cameras().
    class VSG_OCEAN_EXPORT CameraStreams : public vsg::Inherit<vsg::Object, CameraStreams>
    {
    public:
        /// A discovered camera and its pipeline, in discovery order.
        struct Stream
        {
            CameraSensor info;
            vsg::ref_ptr<RenderPipeline> pipeline;
        };

        /// Create against the scene to consume and the formats the host
        /// pipeline uses (the sensor pipelines render offscreen at their own
        /// declared resolutions).
        CameraStreams(const vsg::ref_ptr<Scene>& scene, vsg::ref_ptr<vsg::Device> device,
                      VkFormat colorFormat, VkFormat depthFormat);

        /// Grow with the scene's discovered cameras; returns true when the set
        /// changed (the app may then rebuild previews, topic maps, etc.).
        /// Cheap when nothing changed.
        bool sync();

        /// The LIVE-SCENE sync: grows the set, and when it grew claims the new
        /// render graphs, inserts them into the host's command graph (right
        /// before its last child, the window/composite pass) and closes the
        /// batch with ONE full viewer compile - the step that compiles the
        /// shared scene graph for the NEW views too (a camera renders it under
        /// its own view ID; a model compiled alone only carries the window
        /// view's pipeline implementations - recording one past them is a
        /// SIGSEGV in the Vulkan driver; Scene::addModel the likewise). Returns
        /// whether the stream set grew; the host then refreshes its per-stream
        /// state (topics, previews) from streams().
        bool sync(vsg::Viewer& viewer, vsg::CommandGraph& commandGraph);

        /// Ride each camera's mount frame for this frame (eye at the frame's
        /// origin, looking ahead along its +X by lookAhead) and refresh the
        /// pipelines. The enables are NOT touched (see setOnlyEnabled): a host
        /// may render every camera, e.g. to publish image topics.
        void update();

        /// The [c]-cycle render gate: only the given index renders; a negative
        /// index disables every camera. Use every frame for the gated style.
        void setOnlyEnabled(int index);

        /// The streams, in discovery order.
        const std::vector<Stream>& streams() const { return streams_; }
        size_t size() const { return streams_.size(); }

        /// The render graphs of every camera's pipeline (scene, surface and
        /// composite per camera), to insert into the application's command
        /// graph before its window/composite pass - for hosts that sync once,
        /// before their command graph exists.
        const std::vector<vsg::ref_ptr<vsg::RenderGraph>>& renderGraphs() const { return renderGraphs_; }

        /// The render graphs grown since the previous claim: a host whose models
        /// attach asynchronously claims them after each sync() that returns true
        /// and inserts them into its command graph (anywhere before its
        /// window/composite pass - the per-camera order scene, surface,
        /// composite is kept).
        [[nodiscard]] std::vector<vsg::ref_ptr<vsg::RenderGraph>> claimNewRenderGraphs();

        /// The composited views for the GUI preview panel, labelled by the
        /// cameras' mount frame names.
        [[nodiscard]] std::vector<std::pair<std::string, vsg::ref_ptr<vsg::ImageView>>> views() const;

        /// Capture the composited image of the pipeline of the given mount
        /// frame (a readback at render time - the host owns the frame timing).
        [[nodiscard]] bool capture(const std::string& frameName, RenderPipeline::Capture& image) const;

        /// The ASYNCHRONOUS readback for streaming hosts: submitReadback() queues
        /// the copy and returns the pipeline's slot index without waiting (-1:
        /// every slot in flight, drop the frame); readback() waits that slot,
        /// copies the pixels and recycles it - call it from a worker thread, at
        /// the stream's own pace, so the render loop never blocks on subscribers
        [[nodiscard]] int submitReadback(const std::string& frameName);
        bool readback(const std::string& frameName, int slot, RenderPipeline::Capture& image);

        /// The look-ahead distance of the camera ride [m] - the one
        /// application-level assumption of a vehicle camera view.
        double lookAhead = 8.0;

    protected:
        [[nodiscard]] double verticalFovDegrees(const CameraSensor& info) const;

        vsg::ref_ptr<Scene> scene_;
        vsg::ref_ptr<vsg::Device> device_;
        VkFormat colorFormat_;
        VkFormat depthFormat_;

        std::vector<Stream> streams_;
        std::vector<vsg::ref_ptr<vsg::RenderGraph>> renderGraphs_;
        size_t claimed_ = 0; // render graphs already handed out
    };
}
