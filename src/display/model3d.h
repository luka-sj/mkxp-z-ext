/*
** model3d.h
**
** This file is part of mkxp.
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

#ifndef MODEL3D_H
#define MODEL3D_H

#include "util/disposable.h"

#include <string>
#include <vector>

class Bitmap;
class CustomShader;
struct Model3DPrivate;
struct TEXFBO;
struct Vec4;

class Model3D : public Disposable
{
public:
	/* `mtlFilename` overrides the material file the OBJ names, so one mesh can
	 * render several material/texture variants. */
	Model3D(const char *filename, const char *mtlFilename = nullptr);
	~Model3D();

	/* Transform */
	float getRotationX() const;
	void setRotationX(float value);
	float getRotationY() const;
	void setRotationY(float value);
	float getRotationZ() const;
	void setRotationZ(float value);
	float getScale() const;
	void setScale(float value);
	float getPositionX() const;
	void setPositionX(float value);
	float getPositionY() const;
	void setPositionY(float value);
	float getPositionZ() const;
	void setPositionZ(float value);

	/* Camera */
	float getCameraFOV() const;
	void setCameraFOV(float value);
	float getCameraX() const;
	void setCameraX(float value);
	float getCameraY() const;
	void setCameraY(float value);
	float getCameraZ() const;
	void setCameraZ(float value);

	/* Camera look target. Unset, the camera aims at the bbox centre; setting
	 * any coordinate pins it so the picture plane can be held fixed. */
	float getCameraTargetX() const;
	void setCameraTargetX(float value);
	float getCameraTargetY() const;
	void setCameraTargetY(float value);
	float getCameraTargetZ() const;
	void setCameraTargetZ(float value);

	/* Projection window shift in output px: the direction that would land at
	 * (+shift_x, +shift_y) of the image centre renders centred instead. */
	float getCameraShiftX() const;
	void setCameraShiftX(float value);
	float getCameraShiftY() const;
	void setCameraShiftY(float value);

	/* Lighting */
	float getLightX() const;
	void setLightX(float value);
	float getLightY() const;
	void setLightY(float value);
	float getLightZ() const;
	void setLightZ(float value);
	float getAmbient() const;
	void setAmbient(float value);

	/* Mesh bounds in model units (read-only). The ortho view volume is sized
	 * from the radius, so these make px-per-model-unit computable. */
	float getBBoxRadius() const;
	float getBBoxWidth() const;
	float getBBoxHeight() const;
	float getBBoxDepth() const;
	void getBounds(float min[3], float max[3]) const;

	/* Bounds of the parts no clip moves, or of the whole rest pose when every part moves. */
	void getStillBounds(float min[3], float max[3]) const;

	/* Named clips of a glTF model, empty for an OBJ. A null name poses the mesh at rest,
	 * and seconds past the end of a clip loop. */
	std::vector<std::string> animations() const;
	float animationLength(const char *name) const;
	void animate(const char *name, double seconds);

	/* Scales the posed mesh along its own axes. */
	void setStretch(float x, float y, float z);

	/* Custom shader */
	CustomShader *getShader() const;
	void setShader(CustomShader *shader);

	/* Render the model to a Bitmap */
	Bitmap *render(int width, int height);
	Bitmap *renderTo(Bitmap *target, int width, int height);

	/* Draws the mesh into the bound framebuffer with a ready clip matrix,
	 * testing and writing depth. */
	void drawWorld(const float mvp[16], const float normalMat[16],
	               const Vec4 &tone, const Vec4 &color, float opacity,
	               unsigned int copiesVbo = 0, int copies = 1);

	/* Fills `out` with the mesh transformed once per matrix pair, copies of one material adjacent. */
	void instanceVertices(const float *modelMats, const float *normalMats,
	                      int count, std::vector<float> &out);

private:
	void renderInto(TEXFBO &target, int width, int height);
	void releaseResources();
	const char *klassName() const { return "Model3D"; }

	Model3DPrivate *p;
};

#endif // MODEL3D_H
