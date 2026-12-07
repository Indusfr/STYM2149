// STYM2149 — plugin: OpenGL renderer of the editor's window (Settings > Renderer > OpenGL)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The desktop is still drawn by the CPU into the editor's image (JucePainter); OpenGL only shows it. The image is a
// texture of the graphics card: at each frame only the areas the editor drew are sent to it (glTexSubImage2D), then
// the texture fills the window, one texel per screen pixel, at the display's refresh (swap interval 1). JUCE's
// software renderer copies the image to the window through the system instead. Threads: changed() and show() on the
// message thread, renderOpenGL on JUCE's OpenGL thread; both hold the editor's image lock while they touch the image.
#pragma once

#if STYM_OPENGL

#include <juce_opengl/juce_opengl.h>

#include <memory>
#include <mutex>

namespace stym::plugin {

class GlScreen final : private juce::OpenGLRenderer {
public:
    // Shows `image` (owned by the editor, read under `lock`) in `target`, which JUCE then no longer paints.
    GlScreen(juce::Component& target, std::mutex& lock, const juce::Image& image);
    ~GlScreen() override;

    // Screen pixels per component pixel of the window (0 before the context is made).
    double scale() const noexcept { return context_.getRenderingScale(); }
    // Image pixels drawn again, to send at the next frame; the caller holds the lock.
    void changed(const juce::Rectangle<int>& area);
    void changedAll() noexcept { whole_ = true; }
    void show() { context_.triggerRepaint(); }  // a frame, as soon as the display allows

private:
    void newOpenGLContextCreated() override;
    void renderOpenGL() override;
    void openGLContextClosing() override;

    juce::OpenGLContext context_;
    std::mutex& lock_;
    const juce::Image& image_;
    juce::RectangleList<int> pending_;  // under lock_
    bool whole_ = true;                 // under lock_: the whole image to send (new texture, new image)
    juce::uint32 texture_ = 0, buffer_ = 0;  // GLuint names of the texture and of the corners' buffer
    int textureW_ = 0, textureH_ = 0;
    std::unique_ptr<juce::OpenGLShaderProgram> shader_;
};

}  // namespace stym::plugin

#endif
