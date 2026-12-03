/*
 * Sonata's genie (minimize into the Dock, and back), registered by
 * sonata-resize as "sonata-genie" (Settings > Desktop & Dock: Genie effect).
 *
 * The scene node, render instance and Dock-edge test come from Wayfire's
 * squeezimize effect as it was before its Vulkan port (MIT, Scott Moreau;
 * that port drew nothing on GL -- Vini: no genie at all). The shape is
 * Sonata's own now (Vini, 2026-12: it should feel like WacOS's): the window
 * is a mesh whose rows pour into the Dock bottom first, its sides an S
 * funnel narrowing to the slot, squeezed to the slot's height and faded
 * at the end, in about half a second on macOS's curve (sonata-motion.hpp).
 * Squeezimize's only slid the uncompressed picture down through the funnel
 * and cut it off there, in 269 ms. The picture is fetched before the GL
 * subpass and drawn with its own texture type, as before.
 * Classes renamed: the animate plugin's own symbols live in the same process.
 *
 * The MIT License (MIT)
 *
 * Copyright (c) 2024 Scott Moreau <oreaus@gmail.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include <wayfire/output.hpp>
#include <wayfire/opengl.hpp>
#include <wayfire/core.hpp>
#include <wayfire/view-transform.hpp>
#include <wayfire/signal-definitions.hpp>
#include <wayfire/toplevel-view.hpp>
#include <wayfire/window-manager.hpp>
#include <wayfire/view-transform.hpp>
#include <wayfire/txn/transaction-manager.hpp>
#include <wayfire/render-manager.hpp>
#include <wayfire/scene-render.hpp>
#include <wayfire/util/duration.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <wayfire/plugins/animate/animate.hpp>
#include <algorithm>
#include <vector>
#include "sonata-motion.hpp"


static const char *sonata_genie_vert_source =
    R"(
#version 100

attribute highp vec2 position;
attribute highp vec2 uv_in;

uniform mat4 matrix;

varying highp vec2 uv;

void main() {
    uv = uv_in;
    gl_Position = matrix * vec4(position, 0.0, 1.0);
}
)";

// the mesh does the shape: the picture as it is, faded at the end
static const char *sonata_genie_frag_source =
    R"(
#version 100
@builtin_ext@
@builtin@

precision highp float;

varying highp vec2 uv;
uniform highp float alpha;

void main()
{
    gl_FragColor = get_pixel(uv) * alpha;
}
)";

namespace wf
{
namespace sonata_genie
{
static std::string sonata_genie_transformer_name = "sonata-genie";
using namespace wf::scene;
using namespace wf::animation;
class sonata_genie_animation_t : public duration_t
{
  public:
    using duration_t::duration_t;
    timed_transition_t squeeze{*this};
};
class sonata_genie_transformer : public wf::scene::view_2d_transformer_t
{
  public:
    OpenGL::program_t program;
    wf::geometry_t minimize_target;
    wf::geometry_t animation_geometry;
    sonata_genie_animation_t progression;
    sonata_motion::edge_t edge = sonata_motion::edge_t::bottom;
    bool restoring = false;                 // (its curve kept if reversed halfway)

    /** The window's mesh at this frame: two triangles per cell, the
     * screen's positions and the picture's (GL's, y up). */
    std::vector<GLfloat> mesh_pos, mesh_uv;

    void build_mesh(wf::geometry_t src, double p)
    {
        using namespace sonata_motion;
        const rect_t win{(double)src.x, (double)src.y, (double)src.width, (double)src.height};
        const rect_t slot{(double)minimize_target.x, (double)minimize_target.y,
            (double)minimize_target.width, (double)minimize_target.height};
        // many rows along the way to the Dock (a smooth funnel), a few across
        // (each cell's picture is mapped flat: the sides' S stays smooth)
        const bool across = (edge == edge_t::left) || (edge == edge_t::right);
        const int rows = std::clamp((int)(across ? src.width : src.height) / 8, 24, 96);
        const int cols = 12;
        std::vector<sonata_motion::point_t> pos((rows + 1) * (cols + 1)), pic(pos.size());
        for (int j = 0; j <= rows; j++)
        {
            for (int i = 0; i <= cols; i++)
            {
                double u = (double)i / cols, v = (double)j / rows;
                pos[j * (cols + 1) + i] = genie_point(win, slot, edge, u, v, p);
                pic[j * (cols + 1) + i] = picture_point(u, v, edge);
            }
        }

        mesh_pos.clear();
        mesh_uv.clear();
        for (int j = 0; j < rows; j++)
        {
            for (int i = 0; i < cols; i++)
            {
                const int k[6] = {
                    j * (cols + 1) + i, j * (cols + 1) + i + 1, (j + 1) * (cols + 1) + i + 1,
                    j * (cols + 1) + i, (j + 1) * (cols + 1) + i + 1, (j + 1) * (cols + 1) + i,
                };
                for (int n : k)
                {
                    mesh_pos.push_back(pos[n].x);
                    mesh_pos.push_back(pos[n].y);
                    mesh_uv.push_back(pic[n].x);
                    mesh_uv.push_back(1 - pic[n].y);   // (GL's pictures: y up)
                }
            }
        }
    }

    class simple_node_render_instance_t : public wf::scene::transformer_render_instance_t<sonata_genie_transformer>
    {
        wf::signal::connection_t<node_damage_signal> on_node_damaged =
            [=] (node_damage_signal *ev)
        {
            push_to_parent(ev->region);
        };

        damage_callback push_to_parent;

      public:
        simple_node_render_instance_t(sonata_genie_transformer *self, damage_callback push_damage,
            wf::output_t *output) : wf::scene::transformer_render_instance_t<sonata_genie_transformer>(self,
                push_damage,
                output)
        {
            this->push_to_parent = push_damage;
            self->connect(&on_node_damaged);
        }

        ~simple_node_render_instance_t()
        {}

        void schedule_instructions(
            std::vector<render_instruction_t>& instructions,
            const wf::render_target_t& target, wf::regionf_t& damage) override
        {
            instructions.push_back(render_instruction_t{
                        .instance = this,
                        .target   = target,
                        .damage   = damage & self->get_bounding_box(),
                    });
        }

        void transform_damage_region(wf::regionf_t& damage) override
        {
            damage |= self->animation_geometry;
        }

        void render(const render_instruction_t& data) override
        {
            auto src_box = self->get_children_bounding_box();
            // every point of the mesh lies between the window and the slot
            self->animation_geometry = self->span(src_box);
            const double p = sonata_motion::genie_progress(self->progression.progress(), self->restoring);
            self->build_mesh(src_box, p);

            auto contents = this->get_texture(1.0);
            if (!contents)
            {
                return; // no buffer this frame (out of GPU memory)
            }

            auto src_tex = wf::gles_texture_t{contents};
            data.pass->custom_gles_subpass(data.target, [&]
            {
                // the window's own kind of texture (Vini: the Claude app's
                // window -- a GPU buffer, not plain RGBA -- vanished with no
                // genie: sampled as RGBA it read nothing)
                self->program.use(src_tex.type);
                self->program.uniformMatrix4f("matrix",
                    wf::gles::render_target_orthographic_projection(data.target));
                self->program.attrib_pointer("position", 2, 0, self->mesh_pos.data());
                self->program.attrib_pointer("uv_in", 2, 0, self->mesh_uv.data());
                self->program.uniform1f("alpha", sonata_motion::genie_alpha(p));
                self->program.set_active_texture(src_tex);
                GL_CALL(glEnable(GL_BLEND));
                GL_CALL(glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA));   // (premultiplied: the fade too)
                gles::for_each_scissor_rect(data.target, data.damage, [&]
                {
                    GL_CALL(glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(self->mesh_pos.size() / 2)));
                });
                self->program.deactivate();
            });
        }
    };

    /** The box holding both the window (b) and the slot. */
    wf::geometry_t span(wf::geometry_t b) const
    {
        const auto& t = minimize_target;
        auto r = b;
        r.x = std::min(b.x, t.x);
        r.y = std::min(b.y, t.y);
        r.width  = std::max(b.x + b.width, t.x + t.width) - r.x;
        r.height = std::max(b.y + b.height, t.y + t.height) - r.y;
        return r;
    }

    sonata_genie_transformer(wayfire_view view, wf::animation_description_t duration,
        wf::geometry_t minimize_target, wf::geometry_t bbox) : wf::scene::view_2d_transformer_t(view)
    {
        this->progression     = sonata_genie_animation_t{wf::create_option<>(duration)};
        this->minimize_target = minimize_target;
        /* If there is no minimize target set, minimize to the bottom center of the output */
        if ((this->minimize_target.width <= 0) || (this->minimize_target.height <= 0))
        {
            if (auto output = view->get_output())
            {
                auto og = output->get_relative_geometry();
                this->minimize_target.x     = og.width / 2 - 50;
                this->minimize_target.y     = og.height;
                this->minimize_target.width = 100;
                this->minimize_target.height = 50;
            }
        }

        animation_geometry = span(bbox);
        if (auto output = view->get_output())
        {
            auto geom = output->get_relative_geometry();
            edge = sonata_motion::dock_edge(this->minimize_target.x + this->minimize_target.width / 2.0,
                this->minimize_target.y + this->minimize_target.height / 2.0, geom.width, geom.height);
        }

        wf::gles::run_in_context_if_gles([&]
        {
            program.compile(sonata_genie_vert_source, sonata_genie_frag_source);
        });
    }

    wf::geometry_t get_bounding_box() override
    {
        return this->animation_geometry;
    }

    void gen_render_instances(std::vector<render_instance_uptr>& instances,
        damage_callback push_damage, wf::output_t *shown_on) override
    {
        instances.push_back(std::make_unique<simple_node_render_instance_t>(
            this, push_damage, shown_on));
    }

    void init_animation(bool squeeze)
    {
        restoring = !squeeze;
        if (!squeeze)
        {
            this->progression.reverse();
        }

        this->progression.start();
    }

    virtual ~sonata_genie_transformer()
    {
        wf::gles::run_in_context_if_gles([&]
        {
            program.free_resources();
        });
    }
};

class sonata_genie_animation : public animate::animation_base_t
{
    wayfire_view view;

  public:
    void init(wayfire_view view, wf::animation_description_t dur, animate::animation_type type) override
    {
        this->view = view;
        pop_transformer(view);
        auto bbox     = view->get_transformed_node()->get_children_bounding_box();
        auto toplevel = wf::toplevel_cast(view);
        wf::dassert(toplevel != nullptr, "We cannot minimize non-toplevel views!");
        auto hint = toplevel->get_minimize_hint();
        auto tmgr = view->get_transformed_node();
        auto node = std::make_shared<wf::sonata_genie::sonata_genie_transformer>(view, dur,
            wf::from_integer_box(hint), bbox);
        tmgr->add_transformer(node, wf::TRANSFORMER_HIGHLEVEL + 1, sonata_genie_transformer_name);
        node->init_animation(type & WF_ANIMATE_HIDING_ANIMATION);
    }

    ~sonata_genie_animation()
    {
        pop_transformer(this->view);
    }

    void pop_transformer(wayfire_view view)
    {
        view->get_transformed_node()->rem_transformer(sonata_genie_transformer_name);
    }

    bool step() override
    {
        auto tmgr = view->get_transformed_node();

        if (auto tr =
                tmgr->get_transformer<sonata_genie_transformer>(sonata_genie_transformer_name))
        {
            auto running = tr->progression.running();
            if (!running)
            {
                return false;
            }

            return running;
        }

        return false;
    }

    void reverse() override
    {
        if (auto tr =
                view->get_transformed_node()->get_transformer<sonata_genie_transformer>(
                    sonata_genie_transformer_name))
        {
            tr->progression.reverse();
        }
    }
};
}
}
