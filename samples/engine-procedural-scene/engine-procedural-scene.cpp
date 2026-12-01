/*
 * File: samples/engine-procedural-scene.cpp
 */

#include "polymer-core/lib-polymer.hpp"
#include "polymer-engine/lib-engine.hpp"
#include "polymer-engine/scene.hpp"
#include "polymer-engine/scene-render.hpp"
#include "polymer-engine/renderer/renderer-core.hpp"

#include "polymer-app-base/glfw-app.hpp"
#include "polymer-app-base/camera-controllers.hpp"
#include "polymer-gfx-gl/gl-texture-view.hpp"

using namespace polymer;

struct sample_engine_procedural_scene final : public polymer_app
{
    perspective_camera cam;
    camera_controller_fps flycam;

    std::unique_ptr<gl_shader_monitor> shaderMonitor;
    std::unique_ptr<simple_texture_view> fullscreen_surface;

    scene the_scene;
    next::pbr_renderer renderer{"../../assets"};
    next::renderer_settings settings;
    double elapsed_s = 0.0;

    sample_engine_procedural_scene();
    ~sample_engine_procedural_scene();

    void on_window_resize(int2 size) override;
    void on_input(const app_input_event & event) override;
    void on_update(const app_update_event & e) override;
    void on_draw() override;
};

sample_engine_procedural_scene::sample_engine_procedural_scene() : polymer_app(1280, 720, "sample-engine-procedural-scene")
{
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    int width, height;
    glfwGetWindowSize(window, &width, &height);
    glViewport(0, 0, width, height);

    shaderMonitor.reset(new gl_shader_monitor());
    fullscreen_surface.reset(new simple_texture_view());

    load_required_renderer_assets("../../assets/", *shaderMonitor);

    the_scene.reset({width, height}, true);

    create_handle_for_asset("debug-icosahedron", make_mesh_from_geometry(make_icosasphere(3))); // gpu mesh
    create_handle_for_asset("debug-icosahedron", make_icosasphere(3)); // cpu mesh

    // Create a renderable mesh entity using the new factory method (1 line instead of 15+!)
    // Auto-registers with collision system automatically.
    the_scene.instantiate_mesh(
        "debug-icosahedron",           // name
        transform(float3(0, 0, 0)),    // pose
        float3(1.f, 1.f, 1.f),         // scale
        "debug-icosahedron"            // mesh/geometry handle
    );

    cam.look_at({ 0, 0, 2 }, { 0, 0.1f, 0 });
    flycam.set_camera(&cam);

    // The old pbr_renderer defaults: cascaded shadows at 4096, the tonemap pass on (exposure 1, gamma 2.2, ACES)
    settings.shadow.enabled = true;
    settings.shadow.resolution = 4096;

    the_scene.resolver->add_search_path("../../assets/");
    the_scene.resolver->resolve();
}

sample_engine_procedural_scene::~sample_engine_procedural_scene() {}

void sample_engine_procedural_scene::on_window_resize(int2 size) {}

void sample_engine_procedural_scene::on_input(const app_input_event & event)
{
    flycam.handle_input(event);
}

void sample_engine_procedural_scene::on_update(const app_update_event & e)
{
    int width, height;
    glfwGetWindowSize(window, &width, &height);
    flycam.update(e.timestep_ms);
    shaderMonitor->poll();
    elapsed_s = e.elapsed_s;

    // Update all objects (calls on_update on each enabled object)
    the_scene.update(e.timestep_ms / 1000.0f);
}

void sample_engine_procedural_scene::on_draw()
{
    glfwMakeContextCurrent(window);

    int width, height;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0) return;

    const float4x4 projectionMatrix = cam.get_projection_matrix(float(width) / float(height));
    next::frame_input frame = gather_frame(the_scene, render_view_from_pose(cam.pose, projectionMatrix));
    frame.time = static_cast<float>(elapsed_s);
    const next::frame_outputs outputs = renderer.render(frame, settings, output_target{0, int4(0, 0, width, height)});

    glUseProgram(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glClearColor(1.f, 0.25f, 0.25f, 1.0f);
    glEnable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);

    fullscreen_surface->draw(outputs.display);

    gl_check_error(__FILE__, __LINE__);

}

int main(int argc, char * argv[])
{
    try
    {
        polymer::parse_app_args(argc, argv);
        sample_engine_procedural_scene app;
        app.main_loop();
    }
    catch (const std::exception & e)
    {
        POLYMER_ERROR("[Fatal] Caught exception: \n" << e.what());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
