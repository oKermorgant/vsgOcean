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

#include <cstdint>
#include <string>

namespace vsgOcean
{
    /// A camera sensor discovered in a model (an SDF <sensor type="camera">, or the
    /// equivalent block of a URDF's <gazebo reference="link"> tag). The camera RIDES
    /// its link frame - the frame named frameName, registered and runtime-movable
    /// like any other model frame - so the mount is model data, and the host
    /// application derives its view purely from the frame's world pose.
    ///
    /// The view convention is the model convention (x-front, z-up), NOT the ROS
    /// optical convention: the sensor block carries the optical frame (bluerov2's
    /// <frame_id>) only as reference for the image pipeline that consumes the
    /// optical frame at the application's discretion.
    struct CameraSensor
    {
        /// The camera's mount frame ("<model>/<link>"-scoped name, as registered).
        std::string frameName;
        /// The sensor's data topic, when declared (e.g. "bluerov2/image").
        std::string topic;
        /// The ROS optical frame carrying the images (x right, y down, z forward)
        /// when declared: SDF <frame_id> / URDF gazebo <optical_frame_id>. The
        /// render view convention stays the link frame (x-front, z-up).
        std::string opticalFrame;
        /// The sensor's own rate [Hz], when declared (SDF <update_rate>).
        double updateRate = 20.0;
        double horizontalFov = 1.047;
        uint32_t width = 640;
        uint32_t height = 480;
        double nearClip = 0.1;
        double farClip = 100.0;
    };
}
