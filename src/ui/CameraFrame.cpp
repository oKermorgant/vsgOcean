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

#include <vsgOcean/ui/CameraFrame.h>

#include <algorithm>

namespace
{
    // a consecutive-update eye jump beyond this resets the manual offset (a
    // target change or a scripted cut - continuous tracking stays below it)
    constexpr double jumpEpsilon{0.5};
    // same for the view direction, in chord length (about 20 degrees)
    constexpr double swingEpsilon{0.35};
}

namespace vsgOcean
{
    CameraFrame::CameraFrame(vsg::ref_ptr<vsg::Camera> camera)
    {
        if (camera && camera->viewMatrix) lookAt_ = camera->viewMatrix.cast<vsg::LookAt>();
    }

    void CameraFrame::setProgrammaticView(const vsg::dvec3& eye, const vsg::dvec3& center, const vsg::dvec3& up)
    {
        if (!lookAt_) return;

        const vsg::dvec3 direction{vsg::normalize(center - eye)};
        const double distance{vsg::length(center - eye)};

        // A programmatic view that CONTINUOUSLY follows a moving frame (a robot
        // riding tf) leaves the manual offset alone - the offset composes on
        // the live view, and resetting on mere motion wiped every drag within
        // one update of the tracking stream. Only a JUMP between consecutive
        // updates (a different target, a scripted cut) resets the offset: a
        // tracking stream moves centimetres per update, a cut moves metres or
        // swings the direction hard
        const bool jumped{hasView_ && (vsg::length(eye - eye_) > jumpEpsilon
                                         || vsg::length(direction - direction_) > swingEpsilon)};

        eye_ = eye;
        up_ = up;
        direction_ = direction;
        distance_ = distance;
        hasView_ = true;

        // the view FOLLOWS every programmatic update - the manual offsets are
        // composed inside applyView, so tracking streams and slow camera
        // flights actually move the view. Without this, the lookAt was only
        // rewritten on jumps or manual input: a smooth flight under the jump
        // threshold left the camera at an intermediate pose (a visible skew),
        // and the Space reset was the only thing re-applying the final view
        if (jumped) reset();
        else applyView();
    }

    void CameraFrame::addLookAround(double yaw, double pitch)
    {
        if (!lookAt_) return;
        yaw_ += yaw;
        pitch_ = std::clamp(pitch_ + pitch, -pitchLimit, pitchLimit);
        applyView();
    }

    void CameraFrame::addDolly(double factor)
    {
        if (!lookAt_) return;
        dolly_ = std::clamp(dolly_ * factor, 0.1, 10.0);
        applyView();
    }

    void CameraFrame::reset()
    {
        yaw_ = 0.0;
        pitch_ = 0.0;
        dolly_ = 1.0;
        applyView();
    }

    void CameraFrame::applyView()
    {
        if (!lookAt_ || !hasView_) return;

        // the manual rotation composes on the programmatic direction: yaw about
        // the programmatic up, then pitch about the (yawed) right axis
        const auto up{vsg::normalize(up_)};
        auto direction{vsg::normalize(direction_)};
        if (std::abs(yaw_) > 0.0)
        {
            const auto rotation{vsg::rotate(yaw_, up)};
            direction = rotation * direction;
        }
        if (std::abs(pitch_) > 0.0)
        {
            auto right{vsg::normalize(vsg::cross(direction, up))};
            const auto rotation{vsg::rotate(pitch_, right)};
            direction = rotation * direction;
        }

        // dolly moves the eye along the view direction (center kept at the
        // programmatic distance along the new direction)
        const auto distance{dolly_ * distance_};
        lookAt_->eye = eye_ - (dolly_ - 1.0) * distance_ * direction;
        lookAt_->center = lookAt_->eye + distance * direction;
        lookAt_->up = up;
    }

    void CameraFrame::apply(vsg::ButtonPressEvent& event)
    {
        if (!lookAt_ || (inputBlocked && inputBlocked())) return;
        dragButton_ = event.mask;
        lastPosition_ = vsg::ivec2(event.x, event.y);
    }

    void CameraFrame::apply(vsg::ButtonReleaseEvent& /*event*/)
    {
        dragButton_ = vsg::BUTTON_MASK_OFF;
    }

    void CameraFrame::apply(vsg::MoveEvent& event)
    {
        if (!lookAt_ || dragButton_ == vsg::BUTTON_MASK_OFF) return;
        if (inputBlocked && inputBlocked()) return;

        const auto window = event.window.get();
        if (!window) return;

        const auto extent = window->extent2D();
        const vsg::ivec2 position(event.x, event.y);
        const auto delta = position - lastPosition_;
        lastPosition_ = position;

        // dragging across the full window width yaws half a turn
        const auto scale = rotateScale / static_cast<double>(extent.width);
        addLookAround(-static_cast<double>(delta.x) * scale, -static_cast<double>(delta.y) * scale);
    }

    void CameraFrame::apply(vsg::ScrollWheelEvent& event)
    {
        if (!lookAt_ || (inputBlocked && inputBlocked())) return;
        addDolly(std::pow(dollyScale, -static_cast<double>(event.delta.y)));
    }

    void CameraFrame::apply(vsg::KeyPressEvent& event)
    {
        if (!lookAt_ || (inputBlocked && inputBlocked())) return;
        if (event.keyBase == vsg::KEY_Space) reset();
    }
}
