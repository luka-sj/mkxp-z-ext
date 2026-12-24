/*
** model3d.cpp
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

#include "model3d.h"
#include "modelrig.h"
#include "bitmap.h"
#include "customshader.h"
#include "sharedstate.h"
#include "debugwriter.h"
#include "filesystem/filesystem.h"
#include "util/exception.h"
#include "gl/gl-fun.h"
#include "gl/gl-meta.h"
#include "gl/gl-util.h"
#include "gl/glstate.h"
#include "gl/shader.h"
#include "gl/programstore.h"

#include "tinyobjloader/tiny_obj_loader.h"

#include <string>
#include <vector>
#include <cstring>
#include <cmath>
#include <sstream>
#include <map>
#include <unordered_map>

#include <SDL_image.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------------ */
/*  Minimal 4x4 / 3x3 matrix math                                    */
/* ------------------------------------------------------------------ */

static void mat4_identity(float m[16])
{
	memset(m, 0, sizeof(float) * 16);
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat4_multiply(float out[16], const float a[16], const float b[16])
{
	float tmp[16];
	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < 4; ++c)
		{
			tmp[c * 4 + r] = 0;
			for (int k = 0; k < 4; ++k)
				tmp[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
		}
	memcpy(out, tmp, sizeof(float) * 16);
}

static void mat4_perspective(float out[16], float fovDeg, float aspect,
                             float zNear, float zFar)
{
	memset(out, 0, sizeof(float) * 16);
	float f = 1.0f / tanf(fovDeg * (float)M_PI / 360.0f);
	out[0]  = f / aspect;
	out[5]  = f;
	out[10] = (zFar + zNear) / (zNear - zFar);
	out[11] = -1.0f;
	out[14] = (2.0f * zFar * zNear) / (zNear - zFar);
}

static void mat4_ortho(float out[16], float left, float right,
                       float bottom, float top,
                       float zNear, float zFar)
{
	memset(out, 0, sizeof(float) * 16);
	out[0]  = 2.0f / (right - left);
	out[5]  = 2.0f / (top - bottom);
	out[10] = -2.0f / (zFar - zNear);
	out[12] = -(right + left) / (right - left);
	out[13] = -(top + bottom) / (top - bottom);
	out[14] = -(zFar + zNear) / (zFar - zNear);
	out[15] = 1.0f;
}

static void mat4_lookAt(float out[16],
                        float eyeX, float eyeY, float eyeZ,
                        float atX,  float atY,  float atZ,
                        float upX,  float upY,  float upZ)
{
	float fx = atX - eyeX, fy = atY - eyeY, fz = atZ - eyeZ;
	float len = sqrtf(fx*fx + fy*fy + fz*fz);
	fx /= len; fy /= len; fz /= len;

	/* side = f x up */
	float sx = fy*upZ - fz*upY;
	float sy = fz*upX - fx*upZ;
	float sz = fx*upY - fy*upX;
	len = sqrtf(sx*sx + sy*sy + sz*sz);
	sx /= len; sy /= len; sz /= len;

	/* u = s x f */
	float ux = sy*fz - sz*fy;
	float uy = sz*fx - sx*fz;
	float uz = sx*fy - sy*fx;

	mat4_identity(out);
	out[0] = sx;  out[4] = sy;  out[8]  = sz;
	out[1] = ux;  out[5] = uy;  out[9]  = uz;
	out[2] = -fx; out[6] = -fy; out[10] = -fz;
	out[12] = -(sx*eyeX + sy*eyeY + sz*eyeZ);
	out[13] = -(ux*eyeX + uy*eyeY + uz*eyeZ);
	out[14] =  (fx*eyeX + fy*eyeY + fz*eyeZ);
}

static void mat4_translate(float out[16], float x, float y, float z)
{
	mat4_identity(out);
	out[12] = x; out[13] = y; out[14] = z;
}

static void mat4_scale(float out[16], float s)
{
	mat4_identity(out);
	out[0] = s; out[5] = s; out[10] = s;
}

static void mat4_rotateX(float out[16], float rad)
{
	mat4_identity(out);
	float c = cosf(rad), s = sinf(rad);
	out[5] = c;  out[6] = s;
	out[9] = -s; out[10] = c;
}

static void mat4_rotateY(float out[16], float rad)
{
	mat4_identity(out);
	float c = cosf(rad), s = sinf(rad);
	out[0] = c;  out[2] = -s;
	out[8] = s;  out[10] = c;
}

static void mat4_rotateZ(float out[16], float rad)
{
	mat4_identity(out);
	float c = cosf(rad), s = sinf(rad);
	out[0] = c;  out[1] = s;
	out[4] = -s; out[5] = c;
}

/* Extract upper-left 3x3 from a 4x4, then compute its inverse-transpose
 * (used for transforming normals). Output is a 3x3 stored as 9 floats. */
static void mat4_normalMat3(float out[9], const float mv[16])
{
	/* Upper-left 3x3 of model-view */
	float a = mv[0], b = mv[4], c = mv[8];
	float d = mv[1], e = mv[5], f = mv[9];
	float g = mv[2], h = mv[6], i = mv[10];

	float det = a*(e*i - f*h) - b*(d*i - f*g) + c*(d*h - e*g);
	if (fabsf(det) < 1e-8f)
	{
		/* Degenerate — fall back to identity */
		memset(out, 0, sizeof(float) * 9);
		out[0] = out[4] = out[8] = 1.0f;
		return;
	}

	float inv = 1.0f / det;
	/* Inverse-transpose: cofactor matrix / det (already transposed layout) */
	out[0] = (e*i - f*h) * inv;
	out[1] = (c*h - b*i) * inv;
	out[2] = (b*f - c*e) * inv;
	out[3] = (f*g - d*i) * inv;
	out[4] = (a*i - c*g) * inv;
	out[5] = (c*d - a*f) * inv;
	out[6] = (d*h - e*g) * inv;
	out[7] = (b*g - a*h) * inv;
	out[8] = (a*e - b*d) * inv;
}

/* ------------------------------------------------------------------ */
/*  Shader source (embedded via xxd at build time)                    */
/* ------------------------------------------------------------------ */

#include "model3d.vert.xxd"
#include "model3d.frag.xxd"

/* ------------------------------------------------------------------ */
/*  Custom material reader for tinyobjloader (reads via PhysFS)       */
/* ------------------------------------------------------------------ */

class PhysFSMaterialReader : public tinyobj::MaterialReader
{
public:
	PhysFSMaterialReader(const std::string &baseDir,
	                     const std::string &fallbackMtl = "",
	                     const std::string &overrideMtl = "")
	    : baseDir(baseDir), fallbackMtl(fallbackMtl), overrideMtl(overrideMtl)
	{}

	bool operator()(const std::string &matId,
	                std::vector<tinyobj::material_t> *materials,
	                std::map<std::string, int> *matMap,
	                std::string *warn,
	                std::string *err) override
	{
		std::string path = overrideMtl.empty() ? baseDir + matId : overrideMtl;

		SDL_RWops ops;
		bool opened = false;

		/* An explicit override wins; otherwise the mtllib directive path. */
		try
		{
			shState->fileSystem().openReadRaw(ops, path.c_str(), false);
			opened = true;
		}
		catch (const Exception &)
		{
			/* Path may have encoding issues (e.g. Latin-1 é vs UTF-8).
			 * Fall back to the MTL path derived from the OBJ filename,
			 * which was provided by the user in the correct encoding. */
			if (!fallbackMtl.empty())
			{
				try
				{
					shState->fileSystem().openReadRaw(ops, fallbackMtl.c_str(), false);
					opened = true;
					Debug() << "Model3D: MTL fallback succeeded: " << fallbackMtl.c_str();
				}
				catch (const Exception &) {}
			}
		}

		if (!opened)
		{
			if (err)
				*err = "Could not open material file: " + path;
			return false;
		}

		Sint64 size = SDL_RWsize(&ops);
		if (size <= 0)
		{
			SDL_RWclose(&ops);
			if (err)
				*err = "Empty material file: " + path;
			return false;
		}

		std::string buf(size, '\0');
		SDL_RWread(&ops, &buf[0], 1, size);
		SDL_RWclose(&ops);

		std::istringstream stream(buf);
		tinyobj::LoadMtl(matMap, materials, &stream, warn, err);
		return true;
	}

private:
	std::string baseDir;
	std::string fallbackMtl;
	std::string overrideMtl;
};

/* ------------------------------------------------------------------ */
/*  Private data                                                      */
/* ------------------------------------------------------------------ */

struct MaterialGroup
{
	int startVertex;
	int vertexCount;
	GLuint texGL;     /* GL texture ID (owned, deleted in destructor) */
	bool hasTex;
	float diffuseR, diffuseG, diffuseB, diffuseA;
};

struct Model3DPrivate
{
	/* Transform */
	float rotX, rotY, rotZ;
	float scale;
	float posX, posY, posZ;

	/* Camera */
	float fov;
	float camX, camY, camZ;
	float targetX, targetY, targetZ;
	bool hasTarget;
	float shiftX, shiftY;

	/* Lighting */
	float lightX, lightY, lightZ;
	float ambient;

	/* GPU resources */
	GLuint vbo;
	int vertexCount;
	std::vector<float> verts;

	/* Bones and clips of a glTF model, with the mesh before stretching */
	ModelRig *rig;
	std::vector<float> source;
	float stretch[3];
	int poseClip;
	float poseTime;
	float restMin[3], restMax[3];
	float sweepMin[3], sweepMax[3];
	float stillMin[3], stillMax[3];

	/* Shader */
	GLuint program, vertShader, fragShader;
	GLint u_modelMat, u_viewMat, u_projMat, u_normalMat;
	GLint u_lightDir, u_ambient;
	GLint u_diffuseTex, u_diffuseColor;

	/* 1x1 white fallback texture for untextured materials */
	GLuint whiteTex;

	/* Material groups */
	std::vector<MaterialGroup> materials;

	/* Bounding box (computed at load time) */
	float bboxMin[3], bboxMax[3];
	float bboxCenter[3];
	float bboxRadius;

	/* Custom shader (user-provided fragment, compiled with 3D vert) */
	CustomShader *customShader;
	GLuint customProgram, customVert, customFrag;
	GLint cu_modelMat, cu_viewMat, cu_projMat, cu_normalMat;
	GLint cu_lightDir, cu_ambient;
	GLint cu_diffuseTex, cu_diffuseColor;
	std::string customShaderFile;

	Model3DPrivate()
	    : rotX(0), rotY(0), rotZ(0),
	      scale(1.0f),
	      posX(0), posY(0), posZ(0),
	      fov(45.0f),
	      camX(0), camY(0), camZ(5.0f),
	      targetX(0), targetY(0), targetZ(0),
	      hasTarget(false),
	      shiftX(0), shiftY(0),
	      lightX(0.5f), lightY(1.0f), lightZ(0.8f),
	      ambient(0.2f),
	      vbo(0), vertexCount(0),
	      rig(0), poseClip(-1), poseTime(0),
	      program(0), vertShader(0), fragShader(0), whiteTex(0),
	      bboxRadius(1.0f),
	      customShader(0), customProgram(0), customVert(0), customFrag(0)
	{
		bboxMin[0] = bboxMin[1] = bboxMin[2] = 0;
		bboxMax[0] = bboxMax[1] = bboxMax[2] = 0;
		bboxCenter[0] = bboxCenter[1] = bboxCenter[2] = 0;
		stretch[0] = stretch[1] = stretch[2] = 1;
		memset(restMin, 0, sizeof(restMin));
		memset(restMax, 0, sizeof(restMax));
		memset(sweepMin, 0, sizeof(sweepMin));
		memset(sweepMax, 0, sizeof(sweepMax));
		memset(stillMin, 0, sizeof(stillMin));
		memset(stillMax, 0, sizeof(stillMax));
	}

	~Model3DPrivate()
	{
		delete rig;

		for (size_t i = 0; i < materials.size(); ++i)
			if (materials[i].hasTex)
				gl.DeleteTextures(1, &materials[i].texGL);

		if (vbo)
			gl.DeleteBuffers(1, &vbo);
		if (vertShader)
			gl.DeleteShader(vertShader);
		if (fragShader)
			gl.DeleteShader(fragShader);
		if (whiteTex)
			gl.DeleteTextures(1, &whiteTex);
		if (customVert)
			gl.DeleteShader(customVert);
		if (customFrag)
			gl.DeleteShader(customFrag);
	}
};

static std::map<std::pair<int, int>, GLuint> depthPool;

static GLuint sharedDepthRbo(int w, int h)
{
	std::pair<int, int> key(w, h);
	std::map<std::pair<int, int>, GLuint>::iterator it = depthPool.find(key);
	if (it != depthPool.end())
		return it->second;

	if (depthPool.size() >= 16)
	{
		for (it = depthPool.begin(); it != depthPool.end(); ++it)
			gl.DeleteRenderbuffers(1, &it->second);
		depthPool.clear();
	}

	GLuint rbo;
	gl.GenRenderbuffers(1, &rbo);
	gl.BindRenderbuffer(GL_RENDERBUFFER, rbo);
	gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
	depthPool[key] = rbo;
	return rbo;
}

/* ------------------------------------------------------------------ */
/*  Shader compilation helper                                         */
/* ------------------------------------------------------------------ */

static std::string shaderSource(GLenum type, const char *src, int len)
{
	/* Prepend common header (precision defines) just like setupShaderSource */
	extern const uint8_t mkxp_shader_common_h[];
	extern const size_t mkxp_shader_common_h_len;

	std::string source;
	if (gl.glsles)
		source += "#define GLSLES\n";
	if (type == GL_FRAGMENT_SHADER)
		source += "#define FRAGMENT_SHADER\n";
	source.append((const char *)mkxp_shader_common_h, mkxp_shader_common_h_len);
	source.append(src, len);
	return source;
}

static GLuint compileShader(GLenum type, const std::string &source,
                            const char *name)
{
	GLuint shader = gl.CreateShader(type);

	const GLchar *sources[1] = { source.c_str() };
	GLint lengths[1] = { (GLint)source.size() };

	gl.ShaderSource(shader, 1, sources, lengths);
	gl.CompileShader(shader);

	GLint success = 0;
	gl.GetShaderiv(shader, GL_COMPILE_STATUS, &success);
	if (!success)
	{
		GLint logLen = 0;
		gl.GetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
		std::string log(logLen, '\0');
		gl.GetShaderInfoLog(shader, logLen, 0, &log[0]);
		gl.DeleteShader(shader);
		throw Exception(Exception::MKXPError,
		                "Model3D: %s shader compilation failed:\n%s",
		                name, log.c_str());
	}

	return shader;
}

/* Every model drawing with the same fragment source shares one program, since each draw sets all of its uniforms. */
static GLuint sharedProgram(const char *frag, int fragLen, const char *fragName)
{
	static std::unordered_map<std::string, GLuint> programs;

	const std::string key(frag, fragLen);
	std::unordered_map<std::string, GLuint>::const_iterator found = programs.find(key);
	if (found != programs.end())
		return found->second;

	const std::string vertSource = shaderSource(GL_VERTEX_SHADER,
	                                            (const char *)mkxp_shader_model3d_vert,
	                                            mkxp_shader_model3d_vert_len);
	const std::string fragSource = shaderSource(GL_FRAGMENT_SHADER, frag, fragLen);

	GLuint program = gl.CreateProgram();
	if (!ProgramStore::load(program, vertSource, fragSource))
	{
		GLuint vert = 0, fragShader = 0;
		try
		{
			vert = compileShader(GL_VERTEX_SHADER, vertSource, "model3d.vert");
			fragShader = compileShader(GL_FRAGMENT_SHADER, fragSource, fragName);
		}
		catch (const Exception &)
		{
			if (vert)
				gl.DeleteShader(vert);
			gl.DeleteProgram(program);
			throw;
		}

		gl.AttachShader(program, vert);
		gl.AttachShader(program, fragShader);
		gl.BindAttribLocation(program, 0, "a_position");
		gl.BindAttribLocation(program, 1, "a_normal");
		gl.BindAttribLocation(program, 2, "a_texCoord");
		gl.LinkProgram(program);
		gl.DeleteShader(vert);
		gl.DeleteShader(fragShader);

		GLint success = 0;
		gl.GetProgramiv(program, GL_LINK_STATUS, &success);
		if (!success)
		{
			GLint logLen = 0;
			gl.GetProgramiv(program, GL_INFO_LOG_LENGTH, &logLen);
			std::string log(logLen, '\0');
			gl.GetProgramInfoLog(program, logLen, 0, &log[0]);
			gl.DeleteProgram(program);
			throw Exception(Exception::MKXPError,
			                "Model3D: shader link failed:\n%s", log.c_str());
		}

		ProgramStore::save(program, vertSource, fragSource);
	}

	programs[key] = program;
	return program;
}

/* ------------------------------------------------------------------ */
/*  Loading                                                           */
/* ------------------------------------------------------------------ */

static void uploadTexture(SDL_RWops *ops, GLint wrapS, GLint wrapT, MaterialGroup &mg)
{
	SDL_Surface *surf = IMG_Load_RW(ops, 1);
	if (!surf)
	{
		Debug() << "Model3D: IMG_Load_RW failed: " << SDL_GetError();
		return;
	}

	SDL_Surface *rgba = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
	SDL_FreeSurface(surf);
	if (!rgba)
	{
		Debug() << "Model3D: surface convert failed";
		return;
	}

	gl.GenTextures(1, &mg.texGL);
	gl.BindTexture(GL_TEXTURE_2D, mg.texGL);
	gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rgba->w, rgba->h, 0,
	              GL_RGBA, GL_UNSIGNED_BYTE, rgba->pixels);
	/* Nearest, not linear: model textures are pixel art, and
	 * bilinear filtering blurs their texels away. */
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapS);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapT);
	mg.hasTex = true;

	SDL_FreeSurface(rgba);
}

static bool readWhole(const std::string &path, std::string &out)
{
	SDL_RWops ops;
	try
	{
		shState->fileSystem().openReadRaw(ops, path.c_str(), false);
	}
	catch (const Exception &)
	{
		return false;
	}

	const Sint64 size = SDL_RWsize(&ops);
	if (size > 0)
	{
		out.assign(size, '\0');
		out.resize(SDL_RWread(&ops, &out[0], 1, size));
	}
	SDL_RWclose(&ops);
	return !out.empty();
}

static bool isRigFile(const std::string &name)
{
	const size_t dot = name.find_last_of('.');
	if (dot == std::string::npos)
		return false;

	std::string ext = name.substr(dot + 1);
	for (size_t i = 0; i < ext.size(); ++i)
		ext[i] = (char)tolower((unsigned char)ext[i]);
	return ext == "glb" || ext == "gltf";
}

static void boundsOf(const std::vector<float> &verts, float min[3], float max[3])
{
	for (int k = 0; k < 3; ++k)
		min[k] = max[k] = verts.empty() ? 0 : verts[k];
	for (size_t v = 0; v + 8 <= verts.size(); v += 8)
		for (int k = 0; k < 3; ++k)
		{
			if (verts[v + k] < min[k]) min[k] = verts[v + k];
			if (verts[v + k] > max[k]) max[k] = verts[v + k];
		}
}

static void loadObj(Model3DPrivate *p, const std::string &fnStr, const std::string &baseDir,
                    const std::string &objData, const char *mtlFilename,
                    std::vector<float> &allVerts)
{
	/* ---- Parse with tinyobjloader ---- */
	tinyobj::attrib_t attrib;
	std::vector<tinyobj::shape_t> shapes;
	std::vector<tinyobj::material_t> mats;
	std::string warn, err;

	/* Build a fallback MTL path from the OBJ filename (same name, .mtl ext).
	 * The mtllib directive inside the OBJ may have encoding issues
	 * (e.g. Latin-1 vs UTF-8), but the user-provided OBJ path is reliable. */
	std::string mtlFallback;
	size_t dotPos = fnStr.find_last_of('.');
	if (dotPos != std::string::npos)
		mtlFallback = fnStr.substr(0, dotPos) + ".mtl";

	/* An explicit .mtl lets one mesh render several material variants; its
	 * textures still resolve against the OBJ's own baseDir. */
	PhysFSMaterialReader matReader(baseDir, mtlFallback,
	                               mtlFilename ? mtlFilename : "");
	std::istringstream objStream(objData);

	bool ok = tinyobj::LoadObj(&attrib, &shapes, &mats, &warn, &err,
	                           &objStream, &matReader);

	if (!warn.empty())
		Debug() << "Model3D [" << fnStr.c_str() << "] warning: " << warn.c_str();

	if (!ok)
	{
		throw Exception(Exception::MKXPError,
		                "Model3D: Failed to load '%s': %s",
		                fnStr.c_str(), err.c_str());
	}

	/* ---- Build interleaved vertex data, grouped by material ---- */
	/* Map: material_id -> list of floats (pos3 + norm3 + uv2) */
	std::map<int, std::vector<float>> matVerts;

	for (size_t s = 0; s < shapes.size(); ++s)
	{
		const tinyobj::mesh_t &mesh = shapes[s].mesh;
		size_t indexOffset = 0;

		for (size_t f = 0; f < mesh.num_face_vertices.size(); ++f)
		{
			int fv = mesh.num_face_vertices[f];
			int matId = mesh.material_ids[f];

			/* Compute a flat face normal from the first triangle.
			 * Used as fallback when the OBJ normals are missing or NaN. */
			float faceNorm[3] = {0, 1, 0};
			if (fv >= 3)
			{
				tinyobj::index_t i0 = mesh.indices[indexOffset + 0];
				tinyobj::index_t i1 = mesh.indices[indexOffset + 1];
				tinyobj::index_t i2 = mesh.indices[indexOffset + 2];
				float ax = attrib.vertices[3*i0.vertex_index+0];
				float ay = attrib.vertices[3*i0.vertex_index+1];
				float az = attrib.vertices[3*i0.vertex_index+2];
				float bx = attrib.vertices[3*i1.vertex_index+0];
				float by = attrib.vertices[3*i1.vertex_index+1];
				float bz = attrib.vertices[3*i1.vertex_index+2];
				float cx = attrib.vertices[3*i2.vertex_index+0];
				float cy = attrib.vertices[3*i2.vertex_index+1];
				float cz = attrib.vertices[3*i2.vertex_index+2];
				float e1x = bx-ax, e1y = by-ay, e1z = bz-az;
				float e2x = cx-ax, e2y = cy-ay, e2z = cz-az;
				faceNorm[0] = e1y*e2z - e1z*e2y;
				faceNorm[1] = e1z*e2x - e1x*e2z;
				faceNorm[2] = e1x*e2y - e1y*e2x;
				float len = sqrtf(faceNorm[0]*faceNorm[0] +
				                  faceNorm[1]*faceNorm[1] +
				                  faceNorm[2]*faceNorm[2]);
				if (len > 1e-8f)
				{
					faceNorm[0] /= len;
					faceNorm[1] /= len;
					faceNorm[2] /= len;
				}
				else
				{
					/* Degenerate triangle — keep a unit normal so the
					 * shader never normalizes a zero vector. */
					faceNorm[0] = 0; faceNorm[1] = 1; faceNorm[2] = 0;
				}
			}

			for (int v = 0; v < fv; ++v)
			{
				tinyobj::index_t idx = mesh.indices[indexOffset + v];
				std::vector<float> &verts = matVerts[matId];

				/* Position */
				verts.push_back(attrib.vertices[3 * idx.vertex_index + 0]);
				verts.push_back(attrib.vertices[3 * idx.vertex_index + 1]);
				verts.push_back(attrib.vertices[3 * idx.vertex_index + 2]);

				/* Normal — use OBJ normal if valid, else computed face normal */
				bool useObjNormal = false;
				if (idx.normal_index >= 0)
				{
					float nx = attrib.normals[3 * idx.normal_index + 0];
					float ny = attrib.normals[3 * idx.normal_index + 1];
					float nz = attrib.normals[3 * idx.normal_index + 2];
					/* Reject NaN AND zero length: tinyobj's parser fails on a
					 * literal `NaN` in the file and silently yields 0, which
					 * the shader would normalize into NaN and render black. */
					if (!(nx != nx) && !(ny != ny) && !(nz != nz) &&
					    ((nx * nx) + (ny * ny) + (nz * nz)) > 1e-12f)
					{
						verts.push_back(nx);
						verts.push_back(ny);
						verts.push_back(nz);
						useObjNormal = true;
					}
				}
				if (!useObjNormal)
				{
					verts.push_back(faceNorm[0]);
					verts.push_back(faceNorm[1]);
					verts.push_back(faceNorm[2]);
				}

				/* Texcoord */
				if (idx.texcoord_index >= 0)
				{
					verts.push_back(attrib.texcoords[2 * idx.texcoord_index + 0]);
					verts.push_back(1.0f - attrib.texcoords[2 * idx.texcoord_index + 1]);
				}
				else
				{
					verts.push_back(0); verts.push_back(0);
				}
			}
			indexOffset += fv;
		}
	}

	/* Flatten into a single buffer, recording material groups */
	for (auto &kv : matVerts)
	{
		MaterialGroup mg;
		mg.startVertex = (int)(allVerts.size() / 8);
		mg.vertexCount = (int)(kv.second.size() / 8);
		mg.hasTex = false;
		mg.texGL = 0;
		mg.diffuseR = 0.8f;
		mg.diffuseG = 0.8f;
		mg.diffuseB = 0.8f;
		mg.diffuseA = 1.0f;

		int matId = kv.first;
		if (matId >= 0 && matId < (int)mats.size())
		{
			const tinyobj::material_t &mat = mats[matId];
			mg.diffuseR = mat.diffuse[0];
			mg.diffuseG = mat.diffuse[1];
			mg.diffuseB = mat.diffuse[2];
			mg.diffuseA = (mat.dissolve > 0) ? mat.dissolve : 1.0f;

			if (!mat.diffuse_texname.empty())
			{
				std::string texPath = baseDir + mat.diffuse_texname;

				Debug() << "Model3D: loading texture: " << texPath.c_str();

				/* Load texture via PhysFS + SDL_image directly,
				 * bypassing Bitmap's path resolution which can
				 * fail with extensions or special characters. */
				SDL_RWops texOps;
				try
				{
					shState->fileSystem().openReadRaw(texOps, texPath.c_str(), false);
					uploadTexture(&texOps, GL_REPEAT, GL_REPEAT, mg);
				}
				catch (const Exception &)
				{
					Debug() << "Model3D: texture not found: " << texPath.c_str();
				}
			}
		}

		p->materials.push_back(mg);
		allVerts.insert(allVerts.end(), kv.second.begin(), kv.second.end());
	}
}

static void loadRig(Model3DPrivate *p, const std::string &fnStr, const std::string &baseDir,
                    const std::string &contents, const char *mtlFilename)
{
	p->rig = new ModelRig(fnStr, contents, readWhole);

	/* An explicit .mtl replaces the materials it names. */
	std::vector<tinyobj::material_t> others;
	std::map<std::string, int> otherIds;
	if (mtlFilename)
	{
		std::string warn, err;
		PhysFSMaterialReader reader(baseDir, "", mtlFilename);
		if (!reader("", &others, &otherIds, &warn, &err))
			throw Exception(Exception::MKXPError, "Model3D: %s", err.c_str());
	}

	const std::vector<ModelRig::Group> &groups = p->rig->groups();
	for (size_t i = 0; i < groups.size(); ++i)
	{
		MaterialGroup mg;
		mg.startVertex = groups[i].startVertex;
		mg.vertexCount = groups[i].vertexCount;
		mg.hasTex = false;
		mg.texGL = 0;
		mg.diffuseR = mg.diffuseG = mg.diffuseB = 0.8f;
		mg.diffuseA = 1.0f;

		if (groups[i].material >= 0)
		{
			const ModelRig::Material &mat = p->rig->materials()[groups[i].material];
			std::string image = mat.image;
			mg.diffuseR = mat.color[0];
			mg.diffuseG = mat.color[1];
			mg.diffuseB = mat.color[2];
			mg.diffuseA = mat.color[3];

			std::map<std::string, int>::const_iterator other = otherIds.find(mat.name);
			if (other != otherIds.end())
			{
				const tinyobj::material_t &with = others[other->second];
				mg.diffuseR = with.diffuse[0];
				mg.diffuseG = with.diffuse[1];
				mg.diffuseB = with.diffuse[2];
				mg.diffuseA = (with.dissolve > 0) ? with.dissolve : 1.0f;
				image.clear();
				if (!with.diffuse_texname.empty() && !readWhole(baseDir + with.diffuse_texname, image))
					Debug() << "Model3D: texture not found: " << (baseDir + with.diffuse_texname).c_str();
			}

			if (!image.empty())
				uploadTexture(SDL_RWFromConstMem(image.data(), (int)image.size()),
				              mat.wrapS, mat.wrapT, mg);
		}
		p->materials.push_back(mg);
	}
}

/* Fits the bounding box to the stretched rest pose and frames it with the camera. */
static void frameModel(Model3DPrivate *p)
{
	float diagonal = 0;
	for (int k = 0; k < 3; ++k)
	{
		p->bboxMin[k] = p->restMin[k] * p->stretch[k];
		p->bboxMax[k] = p->restMax[k] * p->stretch[k];
		p->bboxCenter[k] = (p->bboxMin[k] + p->bboxMax[k]) * 0.5f;
		diagonal += (p->bboxMax[k] - p->bboxMin[k]) * (p->bboxMax[k] - p->bboxMin[k]);
	}
	p->bboxRadius = sqrtf(diagonal) * 0.5f;

	const float dist = p->bboxRadius / tanf(p->fov * (float)M_PI / 360.0f);
	p->camX = p->bboxCenter[0];
	p->camY = p->bboxCenter[1];
	p->camZ = p->bboxCenter[2] + dist * 1.2f;
}

static void uploadVerts(Model3DPrivate *p)
{
	gl.BindBuffer(GL_ARRAY_BUFFER, p->vbo);
	gl.BufferData(GL_ARRAY_BUFFER, p->verts.size() * sizeof(float), p->verts.data(),
	              p->rig ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
	gl.BindBuffer(GL_ARRAY_BUFFER, 0);
}

/* Writes the stretched mesh from its source and uploads it. */
static void stretchVerts(Model3DPrivate *p)
{
	p->verts = p->source;
	const float *by = p->stretch;
	if (by[0] != 1 || by[1] != 1 || by[2] != 1)
	{
		for (size_t v = 0; v + 8 <= p->verts.size(); v += 8)
		{
			float *vert = &p->verts[v];
			float len = 0;
			for (int k = 0; k < 3; ++k)
			{
				vert[k] *= by[k];
				vert[3 + k] /= by[k];
				len += vert[3 + k] * vert[3 + k];
			}
			len = sqrtf(len);
			for (int k = 0; k < 3 && len > 1e-9f; ++k)
				vert[3 + k] /= len;
		}
	}
	uploadVerts(p);
}

/* ------------------------------------------------------------------ */
/*  Constructor                                                       */
/* ------------------------------------------------------------------ */

static void loadModel(Model3DPrivate *p, const char *filename, const char *mtlFilename)
{
	std::string contents;
	SDL_RWops ops;
	shState->fileSystem().openReadRaw(ops, filename, false);

	Sint64 size = SDL_RWsize(&ops);
	if (size <= 0)
	{
		SDL_RWclose(&ops);
		throw Exception(Exception::RGSSError,
		                "Failed to read model file '%s'", filename);
	}

	contents.assign(size, '\0');
	SDL_RWread(&ops, &contents[0], 1, size);
	SDL_RWclose(&ops);

	/* Determine base directory for .mtl / texture paths */
	std::string fnStr(filename);
	std::string baseDir;
	size_t slash = fnStr.find_last_of("/\\");
	if (slash != std::string::npos)
		baseDir = fnStr.substr(0, slash + 1);

	if (isRigFile(fnStr))
	{
		loadRig(p, fnStr, baseDir, contents, mtlFilename);
		p->rig->pose(-1, 0, p->source);
		p->verts = p->source;
	}
	else
	{
		loadObj(p, fnStr, baseDir, contents, mtlFilename, p->verts);
	}

	p->vertexCount = (int)(p->verts.size() / 8);
	boundsOf(p->verts, p->restMin, p->restMax);
	memcpy(p->sweepMin, p->restMin, sizeof(p->restMin));
	memcpy(p->sweepMax, p->restMax, sizeof(p->restMax));

	std::vector<float> still;
	const std::vector<bool> moving = p->rig ? p->rig->movingVertices() : std::vector<bool>();
	for (size_t i = 0; i < moving.size(); ++i)
		if (!moving[i])
			still.insert(still.end(), p->verts.begin() + i * 8, p->verts.begin() + (i + 1) * 8);
	boundsOf(still.empty() ? p->verts : still, p->stillMin, p->stillMax);

	/* Culling needs a box that holds the mesh through every clip. */
	const int steps = 24;
	std::vector<float> posed;
	for (int clip = 0; p->rig && clip < p->rig->clipCount(); ++clip)
		for (int step = 0; step <= steps; ++step)
		{
			float min[3], max[3];
			p->rig->pose(clip, p->rig->clipLength(clip) * step / steps, posed);
			boundsOf(posed, min, max);
			for (int k = 0; k < 3; ++k)
			{
				if (min[k] < p->sweepMin[k]) p->sweepMin[k] = min[k];
				if (max[k] > p->sweepMax[k]) p->sweepMax[k] = max[k];
			}
		}

	if (p->vertexCount > 0)
		frameModel(p);

	gl.GenBuffers(1, &p->vbo);
	uploadVerts(p);

	/* ---- Compile 3D shader ---- */
	p->program = sharedProgram((const char *)mkxp_shader_model3d_frag,
	                           mkxp_shader_model3d_frag_len, "model3d.frag");

	p->u_modelMat     = gl.GetUniformLocation(p->program, "u_modelMat");
	p->u_viewMat      = gl.GetUniformLocation(p->program, "u_viewMat");
	p->u_projMat      = gl.GetUniformLocation(p->program, "u_projMat");
	p->u_normalMat    = gl.GetUniformLocation(p->program, "u_normalMat");
	p->u_lightDir     = gl.GetUniformLocation(p->program, "u_lightDir");
	p->u_ambient      = gl.GetUniformLocation(p->program, "u_ambient");
	p->u_diffuseTex   = gl.GetUniformLocation(p->program, "u_diffuseTex");
	p->u_diffuseColor = gl.GetUniformLocation(p->program, "u_diffuseColor");

	/* Create a 1x1 white fallback texture for untextured materials */
	static const uint8_t white[] = { 255, 255, 255, 255 };
	gl.GenTextures(1, &p->whiteTex);
	gl.BindTexture(GL_TEXTURE_2D, p->whiteTex);
	gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0,
	              GL_RGBA, GL_UNSIGNED_BYTE, white);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

Model3D::Model3D(const char *filename, const char *mtlFilename)
{
	p = new Model3DPrivate;

	try
	{
		loadModel(p, filename, mtlFilename);
	}
	catch (...)
	{
		delete p;
		throw;
	}
}

Model3D::~Model3D()
{
	dispose();
}

/* ------------------------------------------------------------------ */
/*  Property accessors                                                */
/* ------------------------------------------------------------------ */

#define DEF_ATTR_SIMPLE_M3D(name, field) \
	float Model3D::get##name() const { guardDisposed(); return p->field; } \
	void  Model3D::set##name(float v) { guardDisposed(); p->field = v; }

DEF_ATTR_SIMPLE_M3D(RotationX, rotX)
DEF_ATTR_SIMPLE_M3D(RotationY, rotY)
DEF_ATTR_SIMPLE_M3D(RotationZ, rotZ)
DEF_ATTR_SIMPLE_M3D(Scale, scale)
DEF_ATTR_SIMPLE_M3D(PositionX, posX)
DEF_ATTR_SIMPLE_M3D(PositionY, posY)
DEF_ATTR_SIMPLE_M3D(PositionZ, posZ)
DEF_ATTR_SIMPLE_M3D(CameraFOV, fov)
DEF_ATTR_SIMPLE_M3D(CameraX, camX)
DEF_ATTR_SIMPLE_M3D(CameraY, camY)
DEF_ATTR_SIMPLE_M3D(CameraZ, camZ)
DEF_ATTR_SIMPLE_M3D(CameraShiftX, shiftX)
DEF_ATTR_SIMPLE_M3D(CameraShiftY, shiftY)

/* Target getters report the effective aim; the first set seeds the other two
 * coordinates from the bbox centre so a single-axis set stays sensible. */
#define DEF_ATTR_TARGET_M3D(name, field, axis) \
	float Model3D::getCameraTarget##name() const \
	{ \
		guardDisposed(); \
		return p->hasTarget ? p->field : p->bboxCenter[axis]; \
	} \
	void Model3D::setCameraTarget##name(float v) \
	{ \
		guardDisposed(); \
		if (!p->hasTarget) \
		{ \
			p->targetX = p->bboxCenter[0]; \
			p->targetY = p->bboxCenter[1]; \
			p->targetZ = p->bboxCenter[2]; \
			p->hasTarget = true; \
		} \
		p->field = v; \
	}

DEF_ATTR_TARGET_M3D(X, targetX, 0)
DEF_ATTR_TARGET_M3D(Y, targetY, 1)
DEF_ATTR_TARGET_M3D(Z, targetZ, 2)

#undef DEF_ATTR_TARGET_M3D
DEF_ATTR_SIMPLE_M3D(LightX, lightX)
DEF_ATTR_SIMPLE_M3D(LightY, lightY)
DEF_ATTR_SIMPLE_M3D(LightZ, lightZ)
DEF_ATTR_SIMPLE_M3D(Ambient, ambient)

#undef DEF_ATTR_SIMPLE_M3D

/* Read-only mesh bounds, in model units. The orthographic view volume is sized
 * `bboxRadius * 1.2`, so these let a caller compute px-per-model-unit for a
 * requested bitmap size instead of calibrating by eye. */
float Model3D::getBBoxRadius() const
{
	guardDisposed();
	return p->bboxRadius;
}

float Model3D::getBBoxWidth() const
{
	guardDisposed();
	return p->bboxMax[0] - p->bboxMin[0];
}

float Model3D::getBBoxHeight() const
{
	guardDisposed();
	return p->bboxMax[1] - p->bboxMin[1];
}

float Model3D::getBBoxDepth() const
{
	guardDisposed();
	return p->bboxMax[2] - p->bboxMin[2];
}

void Model3D::getBounds(float min[3], float max[3]) const
{
	guardDisposed();

	for (int k = 0; k < 3; ++k)
	{
		min[k] = p->sweepMin[k] * p->stretch[k];
		max[k] = p->sweepMax[k] * p->stretch[k];
	}
}

void Model3D::getStillBounds(float min[3], float max[3]) const
{
	guardDisposed();

	for (int k = 0; k < 3; ++k)
	{
		min[k] = p->stillMin[k] * p->stretch[k];
		max[k] = p->stillMax[k] * p->stretch[k];
	}
}

/* ------------------------------------------------------------------ */
/*  Animation                                                         */
/* ------------------------------------------------------------------ */

static int clipNamed(const Model3DPrivate *p, const char *name)
{
	const int clip = p->rig ? p->rig->findClip(name) : -1;
	if (clip < 0)
		throw Exception(Exception::ArgumentError, "Model3D: no animation named '%s'", name);
	return clip;
}

std::vector<std::string> Model3D::animations() const
{
	guardDisposed();

	std::vector<std::string> names;
	for (int i = 0; p->rig && i < p->rig->clipCount(); ++i)
		names.push_back(p->rig->clipName(i));
	return names;
}

float Model3D::animationLength(const char *name) const
{
	guardDisposed();
	return p->rig ? p->rig->clipLength(clipNamed(p, name)) : (float)clipNamed(p, name);
}

void Model3D::animate(const char *name, double seconds)
{
	guardDisposed();

	if (!p->rig && !name)
		return;
	const int clip = name ? clipNamed(p, name) : -1;
	const double length = clip >= 0 ? p->rig->clipLength(clip) : 0;
	double at = length > 0 ? fmod(seconds, length) : 0;
	if (at < 0)
		at += length;
	if (clip == p->poseClip && (float)at == p->poseTime)
		return;

	p->rig->pose(clip, (float)at, p->source);
	p->poseClip = clip;
	p->poseTime = (float)at;
	stretchVerts(p);
}

void Model3D::setStretch(float x, float y, float z)
{
	guardDisposed();

	if (!(x > 0 && y > 0 && z > 0))
		throw Exception(Exception::ArgumentError, "Model3D: stretch needs three numbers above zero");

	if (p->source.empty())
		p->source = p->verts;
	p->stretch[0] = x;
	p->stretch[1] = y;
	p->stretch[2] = z;
	stretchVerts(p);
	frameModel(p);
}

CustomShader *Model3D::getShader() const
{
	guardDisposed();
	return p->customShader;
}

void Model3D::setShader(CustomShader *shader)
{
	guardDisposed();

	/* Clean up previous custom program */
	p->customProgram = 0;
	if (p->customVert)
	{
		gl.DeleteShader(p->customVert);
		p->customVert = 0;
	}
	if (p->customFrag)
	{
		gl.DeleteShader(p->customFrag);
		p->customFrag = 0;
	}
	p->customShaderFile.clear();
	p->customShader = shader;

	if (!shader || shader->isDisposed())
		return;

	/* Use the source already read by CustomShader */
	const std::string &filename = shader->getFilename();
	const std::string &fragSrc = shader->getSource();

	/* Link with the 3D vertex shader */
	try
	{
		p->customProgram = sharedProgram(fragSrc.c_str(), fragSrc.size(), filename.c_str());
	}
	catch (const Exception &e)
	{
		p->customShader = 0;
		throw Exception(Exception::MKXPError,
		                "Shader '%s' is not compatible with Model3D:\n%s",
		                filename.c_str(), e.msg.c_str());
	}

	/* Look up standard uniform locations in the custom program */
	p->cu_modelMat     = gl.GetUniformLocation(p->customProgram, "u_modelMat");
	p->cu_viewMat      = gl.GetUniformLocation(p->customProgram, "u_viewMat");
	p->cu_projMat      = gl.GetUniformLocation(p->customProgram, "u_projMat");
	p->cu_normalMat    = gl.GetUniformLocation(p->customProgram, "u_normalMat");
	p->cu_lightDir     = gl.GetUniformLocation(p->customProgram, "u_lightDir");
	p->cu_ambient      = gl.GetUniformLocation(p->customProgram, "u_ambient");
	p->cu_diffuseTex   = gl.GetUniformLocation(p->customProgram, "u_diffuseTex");
	p->cu_diffuseColor = gl.GetUniformLocation(p->customProgram, "u_diffuseColor");

	p->customShaderFile = filename;
}

/* ------------------------------------------------------------------ */
/*  render()                                                          */
/* ------------------------------------------------------------------ */

Bitmap *Model3D::render(int width, int height)
{
	guardDisposed();

	if (width <= 0 || height <= 0)
		throw Exception(Exception::RGSSError,
		                "Model3D::render: invalid dimensions %d x %d",
		                width, height);

	/* ---- Create result Bitmap and render directly into its FBO ---- */
	Bitmap *result = new Bitmap(width, height);
	renderInto(result->getGLTypes(), width, height);

	return result;
}

Bitmap *Model3D::renderTo(Bitmap *target, int width, int height)
{
	guardDisposed();
	target->ensureNonMega();
	target->ensureNonAnimated();

	if (width <= 0 || height <= 0 ||
	    width > target->width() || height > target->height())
		throw Exception(Exception::RGSSError,
		                "Model3D::render_to: invalid dimensions %d x %d",
		                width, height);

	target->clear();
	renderInto(target->getGLTypes(), width, height);
	target->taintArea(IntRect(0, 0, width, height));

	return target;
}

static void setEffects(GLuint prog, const Vec4 &tone, const Vec4 &color, float fade)
{
	GLint uTone  = Shader::uniformLocation(prog, "u_tone");
	GLint uColor = Shader::uniformLocation(prog, "u_color");
	GLint uFade  = Shader::uniformLocation(prog, "u_fade");

	if (uTone >= 0)  gl.Uniform4f(uTone, tone.x, tone.y, tone.z, tone.w);
	if (uColor >= 0) gl.Uniform4f(uColor, color.x, color.y, color.z, color.w);
	if (uFade >= 0)  gl.Uniform1f(uFade, fade);
}

void Model3D::instanceVertices(const float *modelMats, const float *normalMats,
                               int count, std::vector<float> &out)
{
	guardDisposed();

	out.clear();
	out.reserve(p->verts.size() * count);

	for (size_t g = 0; g < p->materials.size(); ++g)
	{
		const MaterialGroup &mg = p->materials[g];
		const float *src = p->verts.data() + (size_t)mg.startVertex * 8;

		for (int i = 0; i < count; ++i)
		{
			const float *m = modelMats + i * 16;
			const float *n = normalMats + i * 16;

			for (int v = 0; v < mg.vertexCount; ++v)
			{
				const float *s = src + v * 8;
				out.push_back(m[0] * s[0] + m[4] * s[1] + m[8] * s[2] + m[12]);
				out.push_back(m[1] * s[0] + m[5] * s[1] + m[9] * s[2] + m[13]);
				out.push_back(m[2] * s[0] + m[6] * s[1] + m[10] * s[2] + m[14]);
				out.push_back(n[0] * s[3] + n[4] * s[4] + n[8] * s[5]);
				out.push_back(n[1] * s[3] + n[5] * s[4] + n[9] * s[5]);
				out.push_back(n[2] * s[3] + n[6] * s[4] + n[10] * s[5]);
				out.push_back(s[6]);
				out.push_back(s[7]);
			}
		}
	}
}

void Model3D::drawWorld(const float mvp[16], const float normalMat[16],
                        const Vec4 &tone, const Vec4 &color, float opacity,
                        unsigned int copiesVbo, int copies)
{
	guardDisposed();

	static const float identity[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
	GLuint prog = p->program;

	gl.Enable(GL_DEPTH_TEST);
	gl.DepthFunc(GL_LEQUAL);
	gl.UseProgram(prog);

	if (p->u_projMat >= 0)   gl.UniformMatrix4fv(p->u_projMat, 1, GL_FALSE, mvp);
	if (p->u_viewMat >= 0)   gl.UniformMatrix4fv(p->u_viewMat, 1, GL_FALSE, identity);
	if (p->u_modelMat >= 0)  gl.UniformMatrix4fv(p->u_modelMat, 1, GL_FALSE, identity);
	if (p->u_normalMat >= 0) gl.UniformMatrix4fv(p->u_normalMat, 1, GL_FALSE, normalMat);
	if (p->u_lightDir >= 0)  gl.Uniform3f(p->u_lightDir, p->lightX, p->lightY, p->lightZ);
	if (p->u_ambient >= 0)   gl.Uniform1f(p->u_ambient, p->ambient);
	setEffects(prog, tone, color, 1.0f - opacity);

	gl.BindBuffer(GL_ARRAY_BUFFER, copiesVbo ? copiesVbo : p->vbo);

	const int stride = 8 * sizeof(float);
	gl.EnableVertexAttribArray(0);
	gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void *)0);
	gl.EnableVertexAttribArray(1);
	gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
	                       (void *)(3 * sizeof(float)));
	gl.EnableVertexAttribArray(2);
	gl.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
	                       (void *)(6 * sizeof(float)));

	for (int pass = 0; pass < 2; ++pass)
	{
		const bool translucentPass = (pass == 1);
		gl.DepthMask(translucentPass ? GL_FALSE : GL_TRUE);

		for (size_t i = 0; i < p->materials.size(); ++i)
		{
			const MaterialGroup &mg = p->materials[i];
			if ((mg.diffuseA < 1.0f) != translucentPass)
				continue;

			gl.ActiveTexture(GL_TEXTURE0);
			gl.BindTexture(GL_TEXTURE_2D, mg.hasTex ? mg.texGL : p->whiteTex);
			if (p->u_diffuseTex >= 0) gl.Uniform1i(p->u_diffuseTex, 0);

			if (p->u_diffuseColor >= 0)
			{
				if (mg.hasTex)
					gl.Uniform4f(p->u_diffuseColor, 1.0f, 1.0f, 1.0f, mg.diffuseA);
				else
					gl.Uniform4f(p->u_diffuseColor, mg.diffuseR, mg.diffuseG, mg.diffuseB, mg.diffuseA);
			}

			gl.DrawArrays(GL_TRIANGLES, mg.startVertex * copies, mg.vertexCount * copies);
		}
	}

	gl.DisableVertexAttribArray(0);
	gl.DisableVertexAttribArray(1);
	gl.DisableVertexAttribArray(2);
	gl.BindBuffer(GL_ARRAY_BUFFER, 0);

	gl.Disable(GL_DEPTH_TEST);
	gl.DepthMask(GL_FALSE);
	glState.program.refresh();
}

void Model3D::renderInto(TEXFBO &target, int width, int height)
{
	/* ---- Save GL state ---- */
	glState.viewport.pushSet(IntRect(0, 0, width, height));
	glState.scissorTest.pushSet(false);
	FBO::ID savedFBO = FBO::boundFramebufferID;

	/* Attach a depth renderbuffer to the Bitmap's FBO */
	GLuint depthRbo = sharedDepthRbo(target.width, target.height);
	FBO::bind(target.fbo);
	gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
	                           GL_RENDERBUFFER, depthRbo);

	/* ---- 3D render state ---- */
	gl.Viewport(0, 0, width, height);
	gl.Enable(GL_DEPTH_TEST);
	gl.DepthFunc(GL_LESS);
	gl.DepthMask(GL_TRUE);
	gl.Disable(GL_CULL_FACE);
	gl.Enable(GL_BLEND);
	/* Separate alpha: a non-separate func squares src alpha into the
	 * transparent-cleared target, so a `d 0.4` shadow lands at 0.16. */
	gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
	                     GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	gl.ClearColor(0, 0, 0, 0);
	gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	/* ---- Matrices ---- */
	float proj[16], view[16], model[16];
	float tmp1[16], tmp2[16], tmp3[16], tmp4[16];

	/* Fit the depth range to the mesh: a distant pinhole eye with a 0.1 near
	 * plane collapses depth precision until occlusion becomes draw order. */
	float tgtX = p->hasTarget ? p->targetX : p->bboxCenter[0];
	float tgtY = p->hasTarget ? p->targetY : p->bboxCenter[1];
	float tgtZ = p->hasTarget ? p->targetZ : p->bboxCenter[2];
	float fwdX = tgtX - p->camX, fwdY = tgtY - p->camY, fwdZ = tgtZ - p->camZ;
	float fwdLen = sqrtf(fwdX*fwdX + fwdY*fwdY + fwdZ*fwdZ);
	if (fwdLen < 0.0001f) fwdLen = 1.0f;
	float axial = ((p->bboxCenter[0] - p->camX) * fwdX +
	               (p->bboxCenter[1] - p->camY) * fwdY +
	               (p->bboxCenter[2] - p->camZ) * fwdZ) / fwdLen;
	float zNear = axial - p->bboxRadius * 2.0f;
	if (zNear < 0.1f) zNear = 0.1f;
	float farPlane = axial + p->bboxRadius * 2.0f;
	if (farPlane < zNear + 100.0f) farPlane = zNear + 100.0f;

	if (p->fov <= 0)
	{
		/* Orthographic projection — no perspective distortion.
		 * Size the view volume to fit the model's bounding sphere. */
		float aspect = (float)width / height;
		float halfH = p->bboxRadius * 1.2f;
		float halfW = halfH * aspect;
		float sx = p->shiftX * (2.0f * halfW / width);
		float sy = p->shiftY * (2.0f * halfH / height);
		mat4_ortho(proj, -halfW + sx, halfW + sx, -halfH + sy, halfH + sy,
		           zNear, farPlane);
	}
	else
	{
		mat4_perspective(proj, p->fov, (float)width / height, zNear, farPlane);
		/* Off-axis window: the direction that would land at (shiftX, shiftY)
		 * px from the image centre renders centred instead. */
		proj[8] += 2.0f * p->shiftX / width;
		proj[9] += 2.0f * p->shiftY / height;
	}
	/* Flip projected y so the Bitmap comes back upright, not GL bottom-up. */
	proj[1] = -proj[1]; proj[5] = -proj[5];
	proj[9] = -proj[9]; proj[13] = -proj[13];

	mat4_lookAt(view, p->camX, p->camY, p->camZ, tgtX, tgtY, tgtZ, 0, 1, 0);

	/* Rotate around the base-center of the bounding box so the
	 * building's ground floor stays anchored in place. Sequence:
	 *   1. translate base-center to origin
	 *   2. scale
	 *   3. rotate
	 *   4. translate back + apply user position offset */
	float pivotX = p->bboxCenter[0];
	float pivotY = p->bboxMin[1];
	float pivotZ = p->bboxCenter[2];

	mat4_translate(tmp1, pivotX + p->posX, pivotY + p->posY, pivotZ + p->posZ);
	mat4_rotateY(tmp2, p->rotY * (float)M_PI / 180.0f);
	mat4_multiply(tmp3, tmp1, tmp2);
	mat4_rotateX(tmp2, p->rotX * (float)M_PI / 180.0f);
	mat4_multiply(tmp4, tmp3, tmp2);
	mat4_rotateZ(tmp2, p->rotZ * (float)M_PI / 180.0f);
	mat4_multiply(tmp3, tmp4, tmp2);
	mat4_scale(tmp1, p->scale);
	mat4_multiply(tmp4, tmp3, tmp1);
	mat4_translate(tmp1, -pivotX, -pivotY, -pivotZ);
	mat4_multiply(model, tmp4, tmp1);

	/* Normal matrix: inverse-transpose of model-view 3x3 */
	float mv[16];
	mat4_multiply(mv, view, model);
	float normalMat[9];
	mat4_normalMat3(normalMat, mv);

	/* ---- Bind shader & set uniforms ---- */
	bool useCustom = (p->customShader && !p->customShader->isDisposed()
	                  && p->customProgram);

	GLuint prog      = useCustom ? p->customProgram : p->program;
	GLint uModelMat  = useCustom ? p->cu_modelMat   : p->u_modelMat;
	GLint uViewMat   = useCustom ? p->cu_viewMat    : p->u_viewMat;
	GLint uProjMat   = useCustom ? p->cu_projMat    : p->u_projMat;
	GLint uNormalMat = useCustom ? p->cu_normalMat  : p->u_normalMat;
	GLint uLightDir  = useCustom ? p->cu_lightDir   : p->u_lightDir;
	GLint uAmbient   = useCustom ? p->cu_ambient    : p->u_ambient;
	GLint uDiffTex   = useCustom ? p->cu_diffuseTex : p->u_diffuseTex;
	GLint uDiffColor = useCustom ? p->cu_diffuseColor : p->u_diffuseColor;

	gl.UseProgram(prog);

	if (uProjMat >= 0)   gl.UniformMatrix4fv(uProjMat, 1, GL_FALSE, proj);
	if (uViewMat >= 0)   gl.UniformMatrix4fv(uViewMat, 1, GL_FALSE, view);
	if (uModelMat >= 0)  gl.UniformMatrix4fv(uModelMat, 1, GL_FALSE, model);
	if (uNormalMat >= 0) gl.UniformMatrix4fv(uNormalMat, 1, GL_FALSE, model);
	if (uLightDir >= 0)  gl.Uniform3f(uLightDir, p->lightX, p->lightY, p->lightZ);
	if (uAmbient >= 0)   gl.Uniform1f(uAmbient, p->ambient);
	setEffects(prog, Vec4(), Vec4(), 0.0f);

	/* Apply user-defined uniforms and textures from the Shader object */
	if (useCustom)
	{
		const UniformMap &uniforms = p->customShader->getUniforms();
		for (auto it = uniforms.begin(); it != uniforms.end(); ++it)
		{
			GLint loc = Shader::uniformLocation(prog, it->first);
			if (loc < 0) continue;
			const UniformValue &val = it->second;
			switch (val.type)
			{
			case UNIFORM_FLOAT: gl.Uniform1f(loc, val.data.f); break;
			case UNIFORM_INT:   gl.Uniform1i(loc, val.data.i); break;
			case UNIFORM_VEC2:  gl.Uniform2f(loc, val.data.vec2[0], val.data.vec2[1]); break;
			case UNIFORM_VEC3:  gl.Uniform3f(loc, val.data.vec3[0], val.data.vec3[1], val.data.vec3[2]); break;
			case UNIFORM_VEC4:  gl.Uniform4f(loc, val.data.vec4[0], val.data.vec4[1], val.data.vec4[2], val.data.vec4[3]); break;
			}
		}
	}

	/* ---- Draw mesh ---- */
	gl.BindBuffer(GL_ARRAY_BUFFER, p->vbo);

	const int stride = 8 * sizeof(float);
	gl.EnableVertexAttribArray(0);
	gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void *)0);
	gl.EnableVertexAttribArray(1);
	gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
	                       (void *)(3 * sizeof(float)));
	gl.EnableVertexAttribArray(2);
	gl.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
	                       (void *)(6 * sizeof(float)));

	/* Two passes: opaque geometry first with depth writes, then translucent
	 * with them off. Material groups draw in `.mtl` order, so a translucent
	 * overlay declared early would otherwise depth-reject the very surface it
	 * shades (a shadow quad above a roof). */
	for (int pass = 0; pass < 2; ++pass)
	{
		const bool translucentPass = (pass == 1);
		gl.DepthMask(translucentPass ? GL_FALSE : GL_TRUE);

		for (size_t i = 0; i < p->materials.size(); ++i)
		{
			const MaterialGroup &mg = p->materials[i];
			if ((mg.diffuseA < 1.0f) != translucentPass)
				continue;

			gl.ActiveTexture(GL_TEXTURE0);
			gl.BindTexture(GL_TEXTURE_2D, mg.hasTex ? mg.texGL : p->whiteTex);
			if (uDiffTex >= 0) gl.Uniform1i(uDiffTex, 0);

			/* A diffuse MAP replaces the diffuse colour rather than tinting it:
			 * exporters write a grey Kd beside a full-colour texture (these DS
			 * assets ship 0.78), which only darkens the art. Opacity still comes
			 * from the material, so `d` keeps working. */
			if (uDiffColor >= 0)
			{
				if (mg.hasTex)
					gl.Uniform4f(uDiffColor, 1.0f, 1.0f, 1.0f, mg.diffuseA);
				else
					gl.Uniform4f(uDiffColor, mg.diffuseR, mg.diffuseG, mg.diffuseB, mg.diffuseA);
			}

			gl.DrawArrays(GL_TRIANGLES, mg.startVertex, mg.vertexCount);
		}
	}

	gl.DisableVertexAttribArray(0);
	gl.DisableVertexAttribArray(1);
	gl.DisableVertexAttribArray(2);
	gl.BindBuffer(GL_ARRAY_BUFFER, 0);

	/* ---- Detach depth renderbuffer from Bitmap's FBO ---- */
	gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
	                           GL_RENDERBUFFER, 0);

	/* ---- Restore GL state ---- */
	gl.Disable(GL_DEPTH_TEST);
	gl.DepthMask(GL_FALSE);

	FBO::bind(savedFBO);
	glState.program.refresh();

	glState.scissorTest.pop();
	glState.viewport.pop();
	glState.viewport.refresh();
	glState.clearColor.refresh();
}

void Model3D::releaseResources()
{
	delete p;
}
