/*
** modelrig.h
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

#ifndef MODELRIG_H
#define MODELRIG_H

#include <string>
#include <vector>

struct cgltf_data;
struct cgltf_node;
struct cgltf_primitive;

class ModelRig
{
public:
	struct Material
	{
		std::string name;
		float color[4];
		std::string image;
		int wrapS, wrapT;
	};

	struct Group
	{
		int material;
		int startVertex;
		int vertexCount;
	};

	typedef bool (*FileReader)(const std::string &path, std::string &out);

	/* Throws an Exception when the file cannot be read. */
	ModelRig(const std::string &filename, const std::string &contents, FileReader reader);

	const std::vector<Material> &materials() const { return mats; }
	const std::vector<Group> &groups() const { return grps; }

	int clipCount() const { return (int)clips.size(); }
	const std::string &clipName(int clip) const { return clips[clip].name; }
	float clipLength(int clip) const { return clips[clip].length; }
	int findClip(const std::string &name) const;

	/* Writes position, normal and UV of every vertex. A negative clip is the rest pose. */
	void pose(int clip, float seconds, std::vector<float> &out) const;

	/* Marks every vertex that some clip takes away from the rest pose. */
	std::vector<bool> movingVertices() const;

private:
	struct Node
	{
		int parent;
		bool hasMatrix;
		float matrix[16];
		float t[3], r[4], s[3];
	};

	struct Vertex
	{
		float pos[3], norm[3], uv[2];
		int joints[4];
		float weights[4];
		int node;
		int skin;
	};

	struct Skin
	{
		std::vector<int> joints;
		std::vector<float> inverse;
	};

	struct Channel
	{
		int node;
		int path;
		int step;
		int width;
		std::vector<float> times;
		std::vector<float> values;
	};

	struct Clip
	{
		std::string name;
		float length;
		std::vector<Channel> channels;
	};

	void readNodes(const cgltf_data *data);
	void readSkins(const cgltf_data *data);
	void readMaterials(const cgltf_data *data, const std::string &baseDir, FileReader reader);
	void readMeshes(const cgltf_data *data);
	void readPrimitive(const cgltf_data *data, const cgltf_primitive &prim,
	                   int node, int skin, std::vector<Vertex> &out);
	void readClips(const cgltf_data *data);

	std::vector<Node> nodes;
	std::vector<int> order;
	std::vector<Skin> skins;
	std::vector<Material> mats;
	std::vector<Group> grps;
	std::vector<Vertex> vertices;
	std::vector<Clip> clips;
};

#endif // MODELRIG_H
