/*
 * File: samples/engine-procedural-material.cpp
 */

#include "polymer-core/lib-polymer.hpp"
#include "polymer-engine/lib-engine.hpp"
#include "polymer-app-base/glfw-app.hpp"
#include "polymer-app-base/camera-controllers.hpp"
#include "polymer-gfx-gl/gl-texture-view.hpp"

#include "polymer-engine/ecs/core-ecs.hpp"
#include "polymer-engine/scene.hpp"
#include "polymer-engine/scene-render.hpp"
#include "polymer-engine/object.hpp"
#include "polymer-engine/renderer/renderer-util.hpp"
#include "polymer-engine/renderer/renderer-core.hpp"

using namespace polymer;

struct sample_engine_procedural_material final : public polymer_app
{
    perspective_camera cam;
    camera_controller_fps flycam;

    std::unique_ptr<gl_shader_monitor> shader_monitor;
    std::unique_ptr<simple_texture_view> fullscreen_surface;

    scene the_scene;
    next::pbr_renderer renderer{"../../assets"};
    next::renderer_settings settings;
    double elapsed_s = 0.0;

    sample_engine_procedural_material();
    ~sample_engine_procedural_material();

    void on_window_resize(int2 size) override;
    void on_input(const app_input_event & event) override;
    void on_update(const app_update_event & e) override;
    void on_draw() override;
};

sample_engine_procedural_material::sample_engine_procedural_material() : polymer_app(1280, 720, "sample-engine-procedural-material")
{
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    int width, height;
    glfwGetWindowSize(window, &width, &height);
    glViewport(0, 0, width, height);

    shader_monitor.reset(new gl_shader_monitor());

    fullscreen_surface.reset(new simple_texture_view());

    load_required_renderer_assets("../../assets/", *shader_monitor);

    the_scene.reset({width, height}, true);

    auto gpu_mesh = create_handle_for_asset("debug-icosahedron", make_mesh_from_geometry(make_icosasphere(4)));
    auto cpu_mesh = create_handle_for_asset("debug-icosahedron", make_icosasphere(4));

    shader_monitor->watch("ikeda-shader",
        "../../assets/shaders/renderer/renderer_vert.glsl",
        "assets/ikeda_frag.glsl",
        "../../assets/shaders/renderer");

    // Create a procedural material with custom shader
    auto ikeda_material = std::make_shared<polymer_procedural_material>();
    ikeda_material->shader = shader_handle("ikeda-shader");

    ikeda_material->update_uniform_func = [this, ikeda_material]()
    {
        auto & shader = ikeda_material->compiled_shader->shader;
        shader.bind();
        shader.unbind();
    };
    auto ikeda_material_handle = the_scene.mat_library->register_material("ikeda-material", ikeda_material);

    // Create icosahedron object using instantiate_mesh
    base_object & icosa = the_scene.instantiate_mesh(
        "debug-icosahedron",           // name
        transform(float3(0, 0, 0)),    // pose
        float3(1.f, 1.f, 1.f),         // scale
        "debug-icosahedron"            // mesh/geometry handle
    );

    // Override the default material with our procedural material
    if (auto * mat_comp = icosa.get_component<material_component>())
    {
        mat_comp->material = ikeda_material_handle;
    }

    cam.look_at({ 0, 0, 2 }, { 0, 0.1f, 0 });
    flycam.set_camera(&cam);

    // The old pbr_renderer defaults: cascaded shadows at 4096, the tonemap pass on (exposure 1, gamma 2.2, ACES)
    settings.shadow.enabled = true;
    settings.shadow.resolution = 4096;

    the_scene.resolver->add_search_path("../../assets/");
    the_scene.resolver->add_search_path("assets/");
    the_scene.resolver->resolve();
}

sample_engine_procedural_material::~sample_engine_procedural_material() {}

void sample_engine_procedural_material::on_window_resize(int2 size) {}

void sample_engine_procedural_material::on_input(const app_input_event & event)
{
    flycam.handle_input(event);
}

void sample_engine_procedural_material::on_update(const app_update_event & e)
{
    int width, height;
    glfwGetWindowSize(window, &width, &height);
    flycam.update(e.timestep_ms);
    shader_monitor->poll();
    elapsed_s = e.elapsed_s;
}

void sample_engine_procedural_material::on_draw()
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
        sample_engine_procedural_material app;
        app.main_loop();
    }
    catch (const std::exception & e)
    {
        POLYMER_ERROR("[Fatal] Caught exception: \n" << e.what());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
