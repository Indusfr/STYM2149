// STYM2149 — plugin: OpenGL renderer of the editor's window, see GlScreen.h
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "GlScreen.h"

#if STYM_OPENGL

#include <cmath>

namespace stym::plugin {

using namespace juce::gl;

namespace {

// The texture fills the viewport: v = 0 at the top, the image's first row.
const char* const kVertex = R"(
attribute vec2 position;
varying vec2 uv;
void main() {
    uv = vec2(0.5 * (position.x + 1.0), 0.5 * (1.0 - position.y));
    gl_Position = vec4(position, 0.0, 1.0);
})";

// Opaque: the image's fourth byte (unused in RGB) is ignored.
const char* const kFragment = R"(
varying )" JUCE_MEDIUMP R"( vec2 uv;
uniform sampler2D image;
void main() {
    gl_FragColor = vec4(texture2D(image, uv).rgb, 1.0);
})";

}  // namespace

GlScreen::GlScreen(juce::Component& target, std::mutex& lock, const juce::Image& image) : lock_(lock), image_(image) {
    context_.setRenderer(this);
    context_.setComponentPaintingEnabled(false);  // the image is the whole window
    context_.setContinuousRepainting(false);      // a frame when the editor drew something (show)
    context_.attachTo(target);
}

GlScreen::~GlScreen() { context_.detach(); }

void GlScreen::changed(const juce::Rectangle<int>& area) {
    if (!whole_ && !area.isEmpty()) pending_.add(area);
}

void GlScreen::newOpenGLContextCreated() {
    context_.setSwapInterval(1);  // at the display's refresh, never tearing
    auto shader = std::make_unique<juce::OpenGLShaderProgram>(context_);
    if (shader->addVertexShader(juce::OpenGLHelpers::translateVertexShaderToV3(kVertex)) &&
        shader->addFragmentShader(juce::OpenGLHelpers::translateFragmentShaderToV3(kFragment)) && shader->link())
        shader_ = std::move(shader);
    const GLfloat corners[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    glGenBuffers(1, &buffer_);
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(corners), corners, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    const std::lock_guard<std::mutex> guard(lock_);
    whole_ = true;  // a new context has no texture yet
}

void GlScreen::openGLContextClosing() {
    if (texture_ != 0) glDeleteTextures(1, &texture_);
    if (buffer_ != 0) glDeleteBuffers(1, &buffer_);
    texture_ = buffer_ = 0;
    textureW_ = textureH_ = 0;
    shader_.reset();
}

void GlScreen::renderOpenGL() {
    juce::Component* target = context_.getTargetComponent();
    if (target == nullptr) return;
    const double s = context_.getRenderingScale();
    const int vw = juce::roundToInt(s * target->getWidth()), vh = juce::roundToInt(s * target->getHeight());
    glViewport(0, 0, vw, vh);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    juce::OpenGLHelpers::clear(juce::Colours::black);  // below the image if the proportions differ (paint)
    if (shader_ == nullptr) return;
    int w = 0, h = 0;
    {
        const std::lock_guard<std::mutex> guard(lock_);
        if (!image_.isValid()) return;
        w = image_.getWidth();
        h = image_.getHeight();
        if (texture_ == 0 || w != textureW_ || h != textureH_) {
            if (texture_ == 0) glGenTextures(1, &texture_);
            glBindTexture(GL_TEXTURE_2D, texture_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, juce::JUCE_RGBA_FORMAT, GL_UNSIGNED_BYTE, nullptr);
            textureW_ = w;
            textureH_ = h;
            whole_ = true;
        }
        glBindTexture(GL_TEXTURE_2D, texture_);
        // The image's pixels are 4 bytes in the order of juce::JUCE_RGBA_FORMAT (BGRA here): RGB in 32 bits, or ARGB
        // on macOS. Each area is sent from the image's memory, rows apart by its line stride.
        const juce::Image::BitmapData bits(const_cast<juce::Image&>(image_), juce::Image::BitmapData::readOnly);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, bits.lineStride / bits.pixelStride);
        const auto send = [&](juce::Rectangle<int> r) {
            r = r.getIntersection({0, 0, w, h});
            if (r.isEmpty()) return;
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, r.getX());
            glPixelStorei(GL_UNPACK_SKIP_ROWS, r.getY());
            glTexSubImage2D(GL_TEXTURE_2D, 0, r.getX(), r.getY(), r.getWidth(), r.getHeight(), juce::JUCE_RGBA_FORMAT,
                            GL_UNSIGNED_BYTE, bits.data);
        };
        if (whole_) send({0, 0, w, h});
        else
            for (const juce::Rectangle<int>& r : pending_) send(r);
        pending_.clear();
        whole_ = false;
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    }
    // The image fills the window, as paint() draws it: one texel per screen pixel, the image having the viewport's
    // size (the editor makes it so before each frame; stretched for the frame of a resize).
    shader_->use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glUniform1i(glGetUniformLocation(shader_->getProgramID(), "image"), 0);
    const GLint position = glGetAttribLocation(shader_->getProgramID(), "position");
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    glEnableVertexAttribArray(GLuint(position));
    glVertexAttribPointer(GLuint(position), 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(GLuint(position));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

}  // namespace stym::plugin

#endif
