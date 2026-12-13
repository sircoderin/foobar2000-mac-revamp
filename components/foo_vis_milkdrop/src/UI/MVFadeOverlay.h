//
//  MVFadeOverlay.h
//  foo_vis_milkdrop
//
//  The structure follower's dim and flash: one full-screen triangle in a
//  uniform colour, blended over projectM's frame (GL 3.2 core). Black at
//  `dim`, then white at `flash`. Lives in the projectM instance's context:
//  create, draw and destroy with that context current and locked. draw()
//  restores the GL state it changes, so projectM's next frame is unaffected.
//

#pragma once

#import <OpenGL/gl3.h>

class MVFadeOverlay {
public:
    MVFadeOverlay() = default;
    MVFadeOverlay(const MVFadeOverlay &) = delete;
    MVFadeOverlay &operator=(const MVFadeOverlay &) = delete;

    // Compiles the program and makes the VAO; false (and draw() a no-op) on failure.
    bool create();
    // Into the bound framebuffer and current viewport (projectM's last pass
    // leaves both on the layer's target). Nothing when both are 0.
    void draw(float dim, float flash);
    void destroy();

private:
    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLint colorLoc_ = -1;
};
