/*
 ** sprite-binding.cpp
 **
 ** This file is part of mkxp.
 **
 ** Copyright (C) 2013 - 2021 Amaryllis Kulla <ancurio@mapleshrine.eu>
 **
 ** mkxp is free software: you can redistribute it and/or modify
 ** it under the terms of the GNU General Public License as published by
 ** the Free Software Foundation, either version 2 of the License, or
 ** (at your option) any later version.
 **
 ** mkxp is distributed in the hope that it will be useful,
 ** but WITHOUT ANY WARRANTY; without even the implied warranty of
 ** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 ** GNU General Public License for more details.
 **
 ** You should have received a copy of the GNU General Public License
 ** along with mkxp.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "binding-types.h"
#include "binding-util.h"
#include "disposable-binding.h"
#include "flashable-binding.h"
#include "sceneelement-binding.h"
#include "sharedstate.h"
#include "sprite.h"
#include "viewportelement-binding.h"
#include "display/customshader.h"
#include "display/model3d.h"

#include <string.h>
#include <vector>

#if RAPI_FULL > 187
DEF_TYPE(Sprite);
#else
DEF_ALLOCFUNC(Sprite);
#endif

RB_METHOD(spriteInitialize) {
    GFX_LOCK;
    Sprite *s = viewportElementInitialize<Sprite>(argc, argv, self);
    
    setPrivateData(self, s);
    
    /* Wrap property objects */
    s->initDynAttribs();
    
    wrapProperty(self, &s->getSrcRect(), "src_rect", RectType);
    wrapProperty(self, &s->getColor(), "color", ColorType);
    wrapProperty(self, &s->getTone(), "tone", ToneType);
    
    GFX_UNLOCK;
    return self;
}

DEF_GFX_PROP_OBJ_REF(Sprite, Bitmap, Bitmap, "bitmap")
DEF_GFX_PROP_OBJ_REF(Sprite, Bitmap, Pattern, "pattern")
DEF_GFX_PROP_OBJ_REF(Sprite, CustomShader, Shader, "@shader")
DEF_GFX_PROP_OBJ_VAL(Sprite, Rect, SrcRect, "src_rect")
DEF_GFX_PROP_OBJ_VAL(Sprite, Color, Color, "color")
DEF_GFX_PROP_OBJ_VAL(Sprite, Tone, Tone, "tone")

DEF_GFX_PROP_F(Sprite, X)
DEF_GFX_PROP_F(Sprite, Y)
DEF_GFX_PROP_F(Sprite, OX)
DEF_GFX_PROP_F(Sprite, OY)
DEF_GFX_PROP_I(Sprite, BushDepth)
DEF_GFX_PROP_I(Sprite, BushOpacity)
DEF_GFX_PROP_I(Sprite, Opacity)
DEF_GFX_PROP_I(Sprite, BlendType)
DEF_GFX_PROP_I(Sprite, PatternBlendType)
DEF_GFX_PROP_I(Sprite, PatternOpacity)
DEF_GFX_PROP_I(Sprite, PatternScrollX)
DEF_GFX_PROP_I(Sprite, PatternScrollY)
DEF_GFX_PROP_I(Sprite, WaveAmp)
DEF_GFX_PROP_I(Sprite, WaveLength)
DEF_GFX_PROP_I(Sprite, WaveSpeed)

DEF_GFX_PROP_F(Sprite, ZoomX)
DEF_GFX_PROP_F(Sprite, ZoomY)
DEF_GFX_PROP_F(Sprite, Angle)
DEF_GFX_PROP_F(Sprite, WavePhase)
DEF_GFX_PROP_F(Sprite, PatternZoomX)
DEF_GFX_PROP_F(Sprite, PatternZoomY)

DEF_GFX_PROP_B(Sprite, Mirror)
DEF_GFX_PROP_B(Sprite, PatternTile)
DEF_GFX_PROP_B(Sprite, Invert)

RB_METHOD_GUARD(spriteWidth) {
    RB_UNUSED_PARAM;
    
    Sprite *s = getPrivateData<Sprite>(self);
    
    int value = 0;
    value = s->getWidth();
    
    return rb_fix_new(value);
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteHeight) {
    RB_UNUSED_PARAM;
    
    Sprite *s = getPrivateData<Sprite>(self);
    
    int value = 0;
    value = s->getHeight();
    
    return rb_fix_new(value);
}
RB_METHOD_GUARD_END

RB_METHOD(spriteGetShaders) {
    RB_UNUSED_PARAM;

    /* Return the stored Ruby array directly */
    VALUE ary = rb_iv_get(self, "@shaders");
    if (NIL_P(ary)) {
        ary = rb_ary_new();
        rb_iv_set(self, "@shaders", ary);
    }
    return ary;
}

RB_METHOD_GUARD(spriteSetShaders) {
    Sprite *s = getPrivateData<Sprite>(self);

    VALUE ary;
    rb_get_args(argc, argv, "o", &ary RB_ARG_END);

    std::vector<CustomShader*>& shaders = s->getShaders();
    shaders.clear();

    if (NIL_P(ary)) {
        ary = rb_ary_new();
        rb_iv_set(self, "@shaders", ary);
        return ary;
    }

    if (!RB_TYPE_P(ary, RUBY_T_ARRAY))
        rb_raise(rb_eTypeError, "Expected Array for shaders");

    /* Store the Ruby array */
    rb_iv_set(self, "@shaders", ary);

    /* Sync to C++ vector */
    long len = RARRAY_LEN(ary);
    for (long i = 0; i < len; ++i) {
        VALUE elem = rb_ary_entry(ary, i);
        if (NIL_P(elem)) {
            shaders.push_back(0);
        } else {
#if RAPI_FULL > 187
            CustomShader *shader = getPrivateDataCheck<CustomShader>(elem, CustomShaderType);
#else
            CustomShader *shader = getPrivateDataCheck<CustomShader>(elem, "Shader");
#endif
            shaders.push_back(shader);
        }
    }

    return ary;
}
RB_METHOD_GUARD_END

RB_METHOD(spriteGetCorners) {
    RB_UNUSED_PARAM;

    /* Return the stored Ruby array directly (nil when not set) */
    return rb_iv_get(self, "@corners");
}

DEF_PROP_B(Sprite, Perspective)
DEF_PROP_F(Sprite, Lift)
DEF_PROP_F(Sprite, ScaleBoost)

RB_METHOD_GUARD(spriteGetClosenessLift) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    return s->hasClosenessLift() ? rb_float_new(s->getClosenessLift()) : Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteSetClosenessLift) {
    Sprite *s = getPrivateData<Sprite>(self);

    VALUE arg;
    rb_get_args(argc, argv, "o", &arg RB_ARG_END);

    if (NIL_P(arg)) {
        s->clearClosenessLift();
        return Qnil;
    }

    if (!rb_obj_is_kind_of(arg, rb_cNumeric))
        rb_raise(rb_eTypeError, "Expected Numeric or nil for closeness_lift");

    s->setClosenessLift(NUM2DBL(arg));
    return arg;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteGetCornerLifts) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    if (!s->hasCornerLifts())
        return Qnil;

    float lifts[4];
    s->getCornerLifts(lifts);
    VALUE ary = rb_ary_new2(4);
    for (int i = 0; i < 4; ++i)
        rb_ary_push(ary, rb_float_new(lifts[i]));
    return ary;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteSetCornerLifts) {
    Sprite *s = getPrivateData<Sprite>(self);

    VALUE arg;
    rb_get_args(argc, argv, "o", &arg RB_ARG_END);

    if (NIL_P(arg)) {
        s->clearCornerLifts();
        return Qnil;
    }

    if (!RB_TYPE_P(arg, RUBY_T_ARRAY))
        rb_raise(rb_eTypeError, "Expected Array or nil for corner_lifts");

    if (RARRAY_LEN(arg) != 4)
        rb_raise(rb_eArgError, "corner_lifts expects a 4-element Array [tl,tr,br,bl]");

    float lifts[4];
    for (int i = 0; i < 4; ++i) {
        VALUE e = rb_ary_entry(arg, i);
        if (!rb_obj_is_kind_of(e, rb_cNumeric))
            rb_raise(rb_eTypeError, "corner_lifts elements must be Numeric");
        lifts[i] = (float) NUM2DBL(e);
    }

    s->setCornerLifts(lifts);
    return arg;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteSetCorners) {
    Sprite *s = getPrivateData<Sprite>(self);

    VALUE arg;
    rb_get_args(argc, argv, "o", &arg RB_ARG_END);

    /* nil clears corner geometry, restoring normal rect rendering */
    if (NIL_P(arg)) {
        GFX_GUARD_EXC(s->clearCorners();)
        rb_iv_set(self, "@corners", Qnil);
        return Qnil;
    }

    if (!RB_TYPE_P(arg, RUBY_T_ARRAY))
        rb_raise(rb_eTypeError, "Expected Array or nil for corners");

    if (RARRAY_LEN(arg) != 8)
        rb_raise(rb_eArgError, "corners expects an 8-element Array [x1,y1,x2,y2,x3,y3,x4,y4]");

    Vec2 pts[4];
    for (int i = 0; i < 4; ++i) {
        VALUE xv = rb_ary_entry(arg, i * 2);
        VALUE yv = rb_ary_entry(arg, i * 2 + 1);

        if (!rb_obj_is_kind_of(xv, rb_cNumeric) || !rb_obj_is_kind_of(yv, rb_cNumeric))
            rb_raise(rb_eTypeError, "corners elements must be Numeric");

        pts[i] = Vec2((float) NUM2DBL(xv), (float) NUM2DBL(yv));
    }

    GFX_GUARD_EXC(s->setCorners(pts);)

    /* Stash a defensive copy for the reader */
    rb_iv_set(self, "@corners", rb_ary_dup(arg));

    return arg;
}
RB_METHOD_GUARD_END

DEF_PROP_B(Sprite, WorldSpace)

static size_t meshQuadCount(VALUE data) {
    if (!RB_TYPE_P(data, RUBY_T_STRING))
        rb_raise(rb_eTypeError, "Expected a packed String of mesh records");

    size_t recordBytes = Sprite::meshRecordFloats * sizeof(float);
    size_t bytes = (size_t) RSTRING_LEN(data);
    if (bytes % recordBytes != 0)
        rb_raise(rb_eArgError, "mesh data must hold 12 floats per quad");

    return bytes / recordBytes;
}

RB_METHOD_GUARD(spriteMeshSet) {
    Sprite *s = getPrivateData<Sprite>(self);

    VALUE data;
    rb_get_args(argc, argv, "o", &data RB_ARG_END);

    size_t quads = meshQuadCount(data);
    std::vector<float> records(quads * Sprite::meshRecordFloats);
    if (quads)
        memcpy(&records[0], RSTRING_PTR(data), records.size() * sizeof(float));

    GFX_GUARD_EXC(s->setMesh(quads ? &records[0] : 0, quads);)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteMeshUpdate) {
    Sprite *s = getPrivateData<Sprite>(self);

    int first;
    VALUE data;
    rb_get_args(argc, argv, "io", &first, &data RB_ARG_END);

    if (first < 0)
        rb_raise(rb_eArgError, "mesh index must not be negative");

    size_t quads = meshQuadCount(data);
    std::vector<float> records(quads * Sprite::meshRecordFloats);
    if (quads)
        memcpy(&records[0], RSTRING_PTR(data), records.size() * sizeof(float));

    GFX_GUARD_EXC(s->updateMesh((size_t) first, quads ? &records[0] : 0, quads);)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteMeshClear) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    GFX_GUARD_EXC(s->clearMesh();)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteMeshSize) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    return INT2NUM((int) s->meshSize());
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteWorldAnchorSet) {
    Sprite *s = getPrivateData<Sprite>(self);

    double x, y, z;
    rb_get_args(argc, argv, "fff", &x, &y, &z RB_ARG_END);

    GFX_GUARD_EXC(s->setWorldAnchor((float) x, (float) y, (float) z);)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteWorldAnchorClear) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    GFX_GUARD_EXC(s->clearWorldAnchor();)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteWorldAnchored) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    return rb_bool_new(s->hasWorldAnchor());
}
RB_METHOD_GUARD_END

static size_t worldMeshQuadCount(VALUE data) {
    if (!RB_TYPE_P(data, RUBY_T_STRING))
        rb_raise(rb_eTypeError, "Expected a packed String of world mesh records");

    size_t recordBytes = Sprite::worldMeshRecordFloats * sizeof(float);
    size_t bytes = (size_t) RSTRING_LEN(data);
    if (bytes % recordBytes != 0)
        rb_raise(rb_eArgError, "world mesh data must hold 16 floats per quad");

    return bytes / recordBytes;
}

RB_METHOD_GUARD(spriteWorldMeshSet) {
    Sprite *s = getPrivateData<Sprite>(self);

    VALUE data;
    rb_get_args(argc, argv, "o", &data RB_ARG_END);

    size_t quads = worldMeshQuadCount(data);
    std::vector<float> records(quads * Sprite::worldMeshRecordFloats);
    if (quads)
        memcpy(&records[0], RSTRING_PTR(data), records.size() * sizeof(float));

    GFX_GUARD_EXC(s->setWorldMesh(quads ? &records[0] : 0, quads);)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteWorldMeshUpdate) {
    Sprite *s = getPrivateData<Sprite>(self);

    int first;
    VALUE data;
    rb_get_args(argc, argv, "io", &first, &data RB_ARG_END);

    if (first < 0)
        rb_raise(rb_eArgError, "world mesh index must not be negative");

    size_t quads = worldMeshQuadCount(data);
    std::vector<float> records(quads * Sprite::worldMeshRecordFloats);
    if (quads)
        memcpy(&records[0], RSTRING_PTR(data), records.size() * sizeof(float));

    GFX_GUARD_EXC(s->updateWorldMesh((size_t) first, quads ? &records[0] : 0, quads);)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteWorldMeshClear) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    GFX_GUARD_EXC(s->clearWorldMesh();)

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteWorldMeshSize) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    return INT2NUM((int) s->worldMeshSize());
}
RB_METHOD_GUARD_END

DEF_PROP_I(Sprite, DepthMode)
DEF_PROP_F(Sprite, DepthBias)
DEF_PROP_F(Sprite, ShaderScale)

RB_METHOD_GUARD(spriteWorldModelSet) {
    Sprite *s = getPrivateData<Sprite>(self);

    VALUE modelObj, matrix, normal;
    rb_get_args(argc, argv, "ooo", &modelObj, &matrix, &normal RB_ARG_END);

    size_t bytes = 16 * sizeof(float);
    if (!RB_TYPE_P(matrix, RUBY_T_STRING) || !RB_TYPE_P(normal, RUBY_T_STRING) ||
        RSTRING_LEN(matrix) == 0 || (size_t) RSTRING_LEN(matrix) % bytes != 0 ||
        RSTRING_LEN(normal) != RSTRING_LEN(matrix))
        rb_raise(rb_eArgError, "Expected two packed Strings of 16 floats per copy");

    Model3D *model = getPrivateDataCheck<Model3D>(modelObj, Model3DType);
    size_t count = (size_t) RSTRING_LEN(matrix) / bytes;
    std::vector<float> mats(count * 16), norms(count * 16);
    memcpy(mats.data(), RSTRING_PTR(matrix), count * bytes);
    memcpy(norms.data(), RSTRING_PTR(normal), count * bytes);

    GFX_GUARD_EXC(s->setWorldModel(model, mats.data(), norms.data(), (int) count);)
    rb_iv_set(self, "@world_model", modelObj);

    return Qnil;
}
RB_METHOD_GUARD_END

RB_METHOD_GUARD(spriteWorldModelClear) {
    RB_UNUSED_PARAM;

    Sprite *s = getPrivateData<Sprite>(self);
    GFX_GUARD_EXC(s->clearWorldModel();)
    rb_iv_set(self, "@world_model", Qnil);

    return Qnil;
}
RB_METHOD_GUARD_END

void spriteBindingInit() {
    VALUE klass = rb_define_class("Sprite", rb_cObject);
#if RAPI_FULL > 187
    rb_define_alloc_func(klass, classAllocate<&SpriteType>);
#else
    rb_define_alloc_func(klass, SpriteAllocate);
#endif
    
    disposableBindingInit<Sprite>(klass);
    flashableBindingInit<Sprite>(klass);
    viewportElementBindingInit<Sprite>(klass);
    
    _rb_define_method(klass, "initialize", spriteInitialize);
    
    INIT_PROP_BIND(Sprite, Bitmap, "bitmap");
    INIT_PROP_BIND(Sprite, SrcRect, "src_rect");
    INIT_PROP_BIND(Sprite, X, "x");
    INIT_PROP_BIND(Sprite, Y, "y");
    INIT_PROP_BIND(Sprite, OX, "ox");
    INIT_PROP_BIND(Sprite, OY, "oy");
    INIT_PROP_BIND(Sprite, ZoomX, "zoom_x");
    INIT_PROP_BIND(Sprite, ZoomY, "zoom_y");
    INIT_PROP_BIND(Sprite, Angle, "angle");
    INIT_PROP_BIND(Sprite, Mirror, "mirror");
    INIT_PROP_BIND(Sprite, BushDepth, "bush_depth");
    INIT_PROP_BIND(Sprite, Opacity, "opacity");
    INIT_PROP_BIND(Sprite, BlendType, "blend_type");
    INIT_PROP_BIND(Sprite, Color, "color");
    INIT_PROP_BIND(Sprite, Tone, "tone");
    
    _rb_define_method(klass, "width", spriteWidth);
    _rb_define_method(klass, "height", spriteHeight);
    
    INIT_PROP_BIND(Sprite, BushOpacity, "bush_opacity");
    
    INIT_PROP_BIND(Sprite, Pattern, "pattern");
    INIT_PROP_BIND(Sprite, PatternBlendType, "pattern_blend_type");
    INIT_PROP_BIND(Sprite, PatternTile, "pattern_tile");
    INIT_PROP_BIND(Sprite, PatternOpacity, "pattern_opacity");
    INIT_PROP_BIND(Sprite, PatternScrollX, "pattern_scroll_x");
    INIT_PROP_BIND(Sprite, PatternScrollY, "pattern_scroll_y");
    INIT_PROP_BIND(Sprite, PatternZoomX, "pattern_zoom_x");
    INIT_PROP_BIND(Sprite, PatternZoomY, "pattern_zoom_y");
    INIT_PROP_BIND(Sprite, Invert, "invert");
    
    INIT_PROP_BIND(Sprite, WaveAmp, "wave_amp");
    INIT_PROP_BIND(Sprite, WaveLength, "wave_length");
    INIT_PROP_BIND(Sprite, WaveSpeed, "wave_speed");
    INIT_PROP_BIND(Sprite, WavePhase, "wave_phase");

    INIT_PROP_BIND(Sprite, Shader, "shader");

    _rb_define_method(klass, "shaders", spriteGetShaders);
    _rb_define_method(klass, "shaders=", spriteSetShaders);

    _rb_define_method(klass, "corners", spriteGetCorners);
    _rb_define_method(klass, "corners=", spriteSetCorners);

    INIT_PROP_BIND(Sprite, Perspective, "perspective");
    INIT_PROP_BIND(Sprite, Lift, "lift");
    INIT_PROP_BIND(Sprite, ScaleBoost, "scale_boost");
    _rb_define_method(klass, "closeness_lift", spriteGetClosenessLift);
    _rb_define_method(klass, "closeness_lift=", spriteSetClosenessLift);
    _rb_define_method(klass, "corner_lifts", spriteGetCornerLifts);
    _rb_define_method(klass, "corner_lifts=", spriteSetCornerLifts);

    INIT_PROP_BIND(Sprite, WorldSpace, "world_space");
    _rb_define_method(klass, "mesh_set", spriteMeshSet);
    _rb_define_method(klass, "mesh_update", spriteMeshUpdate);
    _rb_define_method(klass, "mesh_clear", spriteMeshClear);
    _rb_define_method(klass, "mesh_size", spriteMeshSize);

    _rb_define_method(klass, "world_anchor_set", spriteWorldAnchorSet);
    _rb_define_method(klass, "world_anchor_clear", spriteWorldAnchorClear);
    _rb_define_method(klass, "world_anchored?", spriteWorldAnchored);
    _rb_define_method(klass, "world_mesh_set", spriteWorldMeshSet);
    _rb_define_method(klass, "world_mesh_update", spriteWorldMeshUpdate);
    _rb_define_method(klass, "world_mesh_clear", spriteWorldMeshClear);
    _rb_define_method(klass, "world_mesh_size", spriteWorldMeshSize);
    INIT_PROP_BIND(Sprite, DepthMode, "depth_mode");
    INIT_PROP_BIND(Sprite, DepthBias, "depth_bias");
    INIT_PROP_BIND(Sprite, ShaderScale, "shader_scale");
    _rb_define_method(klass, "world_model_set", spriteWorldModelSet);
    _rb_define_method(klass, "world_model_clear", spriteWorldModelClear);
}
