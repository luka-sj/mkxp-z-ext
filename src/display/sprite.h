/*
** sprite.h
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

#ifndef SPRITE_H
#define SPRITE_H

#include <vector>

#include "scene.h"
#include "flashable.h"
#include "disposable.h"
#include "viewport.h"
#include "util.h"

class Bitmap;
struct Color;
struct Tone;
struct Rect;

struct SpritePrivate;

class Sprite : public ViewportElement, public Flashable, public Disposable
{
public:
	Sprite(Viewport *viewport = 0);
	~Sprite();

	int getWidth()  const;
	int getHeight() const;

	void update();

	DECL_ATTR( Bitmap,      Bitmap* )
	DECL_ATTR( SrcRect,     Rect&   )
	DECL_ATTR( X,           float   )
	DECL_ATTR( Y,           float   )
	DECL_ATTR( OX,          float   )
	DECL_ATTR( OY,          float   )
	DECL_ATTR( ZoomX,       float   )
	DECL_ATTR( ZoomY,       float   )
	DECL_ATTR( Angle,       float   )
	DECL_ATTR( Mirror,      bool    )
	DECL_ATTR( BushDepth,   int     )
	DECL_ATTR( BushOpacity, int     )
	DECL_ATTR( Opacity,     int     )
	DECL_ATTR( BlendType,   int     )
	DECL_ATTR( Color,       Color&  )
	DECL_ATTR( Tone,        Tone&   )
    DECL_ATTR( Pattern,     Bitmap* )
    DECL_ATTR( PatternBlendType, int)
    DECL_ATTR( PatternTile, bool    )
    DECL_ATTR( PatternOpacity, int  )
    DECL_ATTR( PatternScrollX, int  )
    DECL_ATTR( PatternScrollY, int  )
    DECL_ATTR( PatternZoomX, float  )
    DECL_ATTR( PatternZoomY, float  )
    DECL_ATTR( Invert,      bool    )
	DECL_ATTR( WaveAmp,     int     )
	DECL_ATTR( WaveLength,  int     )
	DECL_ATTR( WaveSpeed,   int     )
	DECL_ATTR( WavePhase,   float   )
	DECL_ATTR( Shader,      class CustomShader* )
	DECL_ATTR( Shaders,     std::vector<class CustomShader*>& )

	/* Corner geometry: place the rendered quad at four viewport-space
	 * points (TL TR BR BL), bypassing x/y/ox/oy/zoom/angle. */
	void setCorners(const Vec2 (&pts)[4]);
	void clearCorners();

	/* Inputs for the viewport perspective transform; sprites take part
	 * only while perspective is set true. */
	DECL_ATTR( Perspective, bool  )
	DECL_ATTR( Lift,        float )
	DECL_ATTR( ScaleBoost,  float )
	void setClosenessLift(float value);
	void clearClosenessLift();
	bool hasClosenessLift() const;
	float getClosenessLift() const;
	void setCornerLifts(const float (&lifts)[4]);
	void clearCornerLifts();
	bool hasCornerLifts() const;
	void getCornerLifts(float (&out)[4]) const;

	DECL_ATTR( WorldSpace, bool )

	/* Mesh records are 12 floats each: x y w h, src x y w h, lifts TL TR BR BL. */
	static const int meshRecordFloats = 12;
	void setMesh(const float *records, size_t quadCount);
	void updateMesh(size_t first, const float *records, size_t quadCount);
	void clearMesh();
	size_t meshSize() const;

	/* Draws the sprite on an upright plane at a world point through the
	 * viewport camera; x and y are ignored while set. */
	void setWorldAnchor(float x, float y, float z);
	void clearWorldAnchor();
	bool hasWorldAnchor() const;

	/* World mesh records are 16 floats each: x y z of TL TR BR BL, src x y w h. */
	static const int worldMeshRecordFloats = 16;
	void setWorldMesh(const float *records, size_t quadCount);
	void updateWorldMesh(size_t first, const float *records, size_t quadCount);
	void clearWorldMesh();
	size_t worldMeshSize() const;

	/* 0 none, 1 test, 2 test and write. */
	DECL_ATTR( DepthMode, int )

	/* Added to an anchored sprite's depth, in the camera's z units. */
	DECL_ATTR( DepthBias, float )

	/* Draws the sprite's custom shaders at this fraction of the screen size, one over a whole number. */
	DECL_ATTR( ShaderScale, float )

	/* Draws a 3D model through the viewport camera in place of the bitmap;
	 * both matrices are column-major. `count` copies draw together, each
	 * with its own pair of matrices. */
	void setWorldModel(class Model3D *model, const float *modelMats, const float *normalMats, int count = 1);
	void clearWorldModel();

	void initDynAttribs();

private:
	SpritePrivate *p;

	void draw();
	bool batchable() const;
	void onGeometryChange(const Scene::Geometry &);

	void releaseResources();
	const char *klassName() const { return "sprite"; }

	ABOUT_TO_ACCESS_DISP
};

#endif // SPRITE_H
