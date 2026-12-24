/*
** modelrig.cpp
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

#include "modelrig.h"
#include "debugwriter.h"
#include "util/exception.h"

#include "cgltf/cgltf.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

namespace
{

const int WRAP_REPEAT = 10497;

struct DataHolder
{
	cgltf_data *data;
	DataHolder() : data(0) {}
	~DataHolder() { cgltf_free(data); }
};

cgltf_result readFile(const cgltf_memory_options *, const cgltf_file_options *options,
                      const char *path, cgltf_size *size, void **out)
{
	ModelRig::FileReader reader = *(ModelRig::FileReader *)options->user_data;
	std::string contents;
	if (!reader(path, contents))
		return cgltf_result_file_not_found;
	if (*size && contents.size() < *size)
		return cgltf_result_data_too_short;

	*out = malloc(contents.empty() ? 1 : contents.size());
	if (!*out)
		return cgltf_result_out_of_memory;
	memcpy(*out, contents.data(), contents.size());
	*size = contents.size();
	return cgltf_result_success;
}

void releaseFile(const cgltf_memory_options *, const cgltf_file_options *, void *data)
{
	free(data);
}

void multiply(float out[16], const float a[16], const float b[16])
{
	float tmp[16];
	for (int c = 0; c < 4; ++c)
		for (int r = 0; r < 4; ++r)
			tmp[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] +
			                 a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
	memcpy(out, tmp, sizeof(tmp));
}

void compose(float out[16], const float t[3], const float q[4], const float s[3])
{
	const float x = q[0], y = q[1], z = q[2], w = q[3];
	out[0]  = (1 - 2 * (y * y + z * z)) * s[0];
	out[1]  = (2 * (x * y + z * w)) * s[0];
	out[2]  = (2 * (x * z - y * w)) * s[0];
	out[3]  = 0;
	out[4]  = (2 * (x * y - z * w)) * s[1];
	out[5]  = (1 - 2 * (x * x + z * z)) * s[1];
	out[6]  = (2 * (y * z + x * w)) * s[1];
	out[7]  = 0;
	out[8]  = (2 * (x * z + y * w)) * s[2];
	out[9]  = (2 * (y * z - x * w)) * s[2];
	out[10] = (1 - 2 * (x * x + y * y)) * s[2];
	out[11] = 0;
	out[12] = t[0];
	out[13] = t[1];
	out[14] = t[2];
	out[15] = 1;
}

void normalize(float *v, int width)
{
	float len = 0;
	for (int i = 0; i < width; ++i)
		len += v[i] * v[i];
	len = sqrtf(len);
	if (len > 1e-8f)
		for (int i = 0; i < width; ++i)
			v[i] /= len;
}

void slerp(float out[4], const float a[4], const float b[4], float t)
{
	float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	const float sign = dot < 0 ? -1.0f : 1.0f;
	dot = std::min(dot * sign, 1.0f);

	float wa = 1 - t, wb = t;
	if (dot < 0.9995f)
	{
		const float angle = acosf(dot);
		wa = sinf(wa * angle) / sinf(angle);
		wb = sinf(wb * angle) / sinf(angle);
	}
	for (int i = 0; i < 4; ++i)
		out[i] = wa * a[i] + wb * sign * b[i];
	normalize(out, 4);
}

std::vector<float> floatsOf(const cgltf_accessor *accessor)
{
	std::vector<float> out(accessor->count * cgltf_num_components(accessor->type));
	if (!out.empty() && !cgltf_accessor_unpack_floats(accessor, out.data(), out.size()))
		out.clear();
	return out;
}

std::string named(const char *name, const char *fallback, int number)
{
	if (name && *name)
		return name;
	return std::string(fallback) + " " + std::to_string(number);
}

} // namespace

ModelRig::ModelRig(const std::string &filename, const std::string &contents, FileReader reader)
{
	cgltf_options options;
	memset(&options, 0, sizeof(options));
	options.file.read = readFile;
	options.file.release = releaseFile;
	options.file.user_data = &reader;

	DataHolder holder;
	cgltf_result result = cgltf_parse(&options, contents.data(), contents.size(), &holder.data);
	if (result == cgltf_result_success)
		result = cgltf_load_buffers(&options, holder.data, filename.c_str());
	if (result == cgltf_result_success)
		result = cgltf_validate(holder.data);
	if (result != cgltf_result_success)
		throw Exception(Exception::MKXPError, "Model3D: Failed to load '%s': glTF error %d",
		                filename.c_str(), (int)result);

	std::string baseDir;
	const size_t slash = filename.find_last_of("/\\");
	if (slash != std::string::npos)
		baseDir = filename.substr(0, slash + 1);

	readNodes(holder.data);
	readSkins(holder.data);
	readMaterials(holder.data, baseDir, reader);
	readMeshes(holder.data);
	readClips(holder.data);

	if (vertices.empty())
		throw Exception(Exception::MKXPError, "Model3D: '%s' holds no triangles", filename.c_str());
}

int ModelRig::findClip(const std::string &name) const
{
	for (size_t i = 0; i < clips.size(); ++i)
		if (clips[i].name == name)
			return (int)i;
	return -1;
}

void ModelRig::readNodes(const cgltf_data *data)
{
	const int count = (int)data->nodes_count;
	nodes.resize(count);
	std::vector<std::pair<int, int> > depths(count);

	for (int i = 0; i < count; ++i)
	{
		const cgltf_node &src = data->nodes[i];
		Node &node = nodes[i];
		node.parent = src.parent ? (int)cgltf_node_index(data, src.parent) : -1;
		node.hasMatrix = src.has_matrix;
		memcpy(node.matrix, src.matrix, sizeof(node.matrix));
		memcpy(node.t, src.translation, sizeof(node.t));
		memcpy(node.r, src.rotation, sizeof(node.r));
		memcpy(node.s, src.scale, sizeof(node.s));

		int depth = 0;
		for (const cgltf_node *up = src.parent; up; up = up->parent)
			if (++depth > count)
				throw Exception(Exception::MKXPError, "Model3D: the model's nodes form a loop");
		depths[i] = std::make_pair(depth, i);
	}

	std::sort(depths.begin(), depths.end());
	for (int i = 0; i < count; ++i)
		order.push_back(depths[i].second);
}

void ModelRig::readSkins(const cgltf_data *data)
{
	static const float identity[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };

	skins.resize(data->skins_count);
	for (size_t i = 0; i < data->skins_count; ++i)
	{
		const cgltf_skin &src = data->skins[i];
		Skin &skin = skins[i];
		if (src.inverse_bind_matrices)
			skin.inverse = floatsOf(src.inverse_bind_matrices);

		const bool given = skin.inverse.size() >= src.joints_count * 16;
		if (!given)
			skin.inverse.clear();
		for (size_t j = 0; j < src.joints_count; ++j)
		{
			skin.joints.push_back((int)cgltf_node_index(data, src.joints[j]));
			if (!given)
				skin.inverse.insert(skin.inverse.end(), identity, identity + 16);
		}
	}
}

void ModelRig::readMaterials(const cgltf_data *data, const std::string &baseDir, FileReader reader)
{
	for (size_t i = 0; i < data->materials_count; ++i)
	{
		const cgltf_material &src = data->materials[i];
		Material mat;
		mat.name = named(src.name, "material", (int)i + 1);
		for (int k = 0; k < 4; ++k)
			mat.color[k] = src.has_pbr_metallic_roughness ? src.pbr_metallic_roughness.base_color_factor[k] : 1.0f;
		if (src.alpha_mode != cgltf_alpha_mode_blend)
			mat.color[3] = 1.0f;
		mat.wrapS = mat.wrapT = WRAP_REPEAT;

		const cgltf_texture *tex = src.has_pbr_metallic_roughness ?
		                           src.pbr_metallic_roughness.base_color_texture.texture : 0;
		if (tex && tex->sampler)
		{
			if (tex->sampler->wrap_s)
				mat.wrapS = (int)tex->sampler->wrap_s;
			if (tex->sampler->wrap_t)
				mat.wrapT = (int)tex->sampler->wrap_t;
		}

		const cgltf_image *image = tex ? tex->image : 0;
		if (image && image->buffer_view)
		{
			const uint8_t *bytes = cgltf_buffer_view_data(image->buffer_view);
			if (bytes)
				mat.image.assign((const char *)bytes, image->buffer_view->size);
		}
		else if (image && image->uri && strncmp(image->uri, "data:", 5) == 0)
		{
			const char *comma = strstr(image->uri, ";base64,");
			if (comma)
			{
				const char *text = comma + 8;
				size_t length = strlen(text);
				while (length && text[length - 1] == '=')
					--length;

				cgltf_options options;
				memset(&options, 0, sizeof(options));
				void *bytes = 0;
				const size_t size = length * 3 / 4;
				if (cgltf_load_buffer_base64(&options, size, text, &bytes) == cgltf_result_success)
				{
					mat.image.assign((const char *)bytes, size);
					free(bytes);
				}
			}
		}
		else if (image && image->uri)
		{
			std::string uri(image->uri);
			uri.resize(cgltf_decode_uri(&uri[0]));
			if (!reader(baseDir + uri, mat.image))
				Debug() << "Model3D: texture not found: " << (baseDir + uri).c_str();
		}
		mats.push_back(mat);
	}
}

void ModelRig::readMeshes(const cgltf_data *data)
{
	std::map<int, std::vector<Vertex> > byMaterial;
	const cgltf_scene *scene = data->scene ? data->scene : (data->scenes_count ? data->scenes : 0);

	for (size_t i = 0; i < data->nodes_count; ++i)
	{
		const cgltf_node &node = data->nodes[i];
		if (!node.mesh)
			continue;

		if (scene)
		{
			const cgltf_node *root = &node;
			while (root->parent)
				root = root->parent;
			if (std::find(scene->nodes, scene->nodes + scene->nodes_count, root) == scene->nodes + scene->nodes_count)
				continue;
		}

		const int skin = node.skin ? (int)cgltf_skin_index(data, node.skin) : -1;
		for (size_t k = 0; k < node.mesh->primitives_count; ++k)
		{
			const cgltf_primitive &prim = node.mesh->primitives[k];
			if (prim.type != cgltf_primitive_type_triangles || prim.has_draco_mesh_compression)
			{
				Debug() << "Model3D: left out a part that is not made of plain triangles";
				continue;
			}
			const int material = prim.material ? (int)cgltf_material_index(data, prim.material) : -1;
			readPrimitive(data, prim, (int)i, skin, byMaterial[material]);
		}
	}

	for (std::map<int, std::vector<Vertex> >::iterator it = byMaterial.begin(); it != byMaterial.end(); ++it)
	{
		Group group;
		group.material = it->first;
		group.startVertex = (int)vertices.size();
		group.vertexCount = (int)it->second.size();
		grps.push_back(group);
		vertices.insert(vertices.end(), it->second.begin(), it->second.end());
	}
}

void ModelRig::readPrimitive(const cgltf_data *, const cgltf_primitive &prim,
                             int node, int skin, std::vector<Vertex> &out)
{
	const cgltf_texture_view *view = 0;
	if (prim.material && prim.material->has_pbr_metallic_roughness)
		view = &prim.material->pbr_metallic_roughness.base_color_texture;
	int uvSet = view ? view->texcoord : 0;
	if (view && view->has_transform && view->transform.has_texcoord)
		uvSet = view->transform.texcoord;

	const cgltf_accessor *positions = cgltf_find_accessor(&prim, cgltf_attribute_type_position, 0);
	const cgltf_accessor *normals = cgltf_find_accessor(&prim, cgltf_attribute_type_normal, 0);
	const cgltf_accessor *uvs = cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, uvSet);
	const cgltf_accessor *joints = cgltf_find_accessor(&prim, cgltf_attribute_type_joints, 0);
	const cgltf_accessor *weights = cgltf_find_accessor(&prim, cgltf_attribute_type_weights, 0);
	if (!positions)
		return;

	const size_t total = positions->count;
	const std::vector<float> pos = floatsOf(positions);
	const std::vector<float> norm = normals ? floatsOf(normals) : std::vector<float>();
	const std::vector<float> uv = uvs ? floatsOf(uvs) : std::vector<float>();
	const std::vector<float> weight = weights ? floatsOf(weights) : std::vector<float>();
	if (pos.size() < total * 3)
		return;

	const size_t count = (prim.indices ? prim.indices->count : total) / 3 * 3;
	const size_t first = out.size();
	out.reserve(first + count);

	for (size_t i = 0; i < count; ++i)
	{
		const size_t at = prim.indices ? cgltf_accessor_read_index(prim.indices, i) : i;
		if (at >= total)
			throw Exception(Exception::MKXPError, "Model3D: a triangle points past the last vertex");

		Vertex v;
		memset(&v, 0, sizeof(v));
		v.node = node;
		v.skin = -1;
		memcpy(v.pos, &pos[at * 3], sizeof(v.pos));
		if (norm.size() >= total * 3)
			memcpy(v.norm, &norm[at * 3], sizeof(v.norm));
		if (uv.size() >= total * 2)
			memcpy(v.uv, &uv[at * 2], sizeof(v.uv));

		if (view && view->has_transform)
		{
			const cgltf_texture_transform &tr = view->transform;
			const float c = cosf(tr.rotation), s = sinf(tr.rotation);
			const float x = v.uv[0] * tr.scale[0], y = v.uv[1] * tr.scale[1];
			v.uv[0] = c * x + s * y + tr.offset[0];
			v.uv[1] = -s * x + c * y + tr.offset[1];
		}

		if (skin >= 0 && joints && weight.size() >= total * 4)
		{
			cgltf_uint bones[4] = { 0, 0, 0, 0 };
			cgltf_accessor_read_uint(joints, at, bones, 4);
			float sum = 0;
			for (int k = 0; k < 4; ++k)
			{
				const bool known = bones[k] < skins[skin].joints.size();
				v.joints[k] = known ? (int)bones[k] : 0;
				v.weights[k] = known ? weight[at * 4 + k] : 0;
				sum += v.weights[k];
			}
			if (sum > 1e-6f)
			{
				v.skin = skin;
				for (int k = 0; k < 4; ++k)
					v.weights[k] /= sum;
			}
		}
		out.push_back(v);
	}

	for (size_t i = first; i + 2 < out.size(); i += 3)
	{
		float a[3], b[3], n[3];
		for (int k = 0; k < 3; ++k)
		{
			a[k] = out[i + 1].pos[k] - out[i].pos[k];
			b[k] = out[i + 2].pos[k] - out[i].pos[k];
		}
		n[0] = a[1] * b[2] - a[2] * b[1];
		n[1] = a[2] * b[0] - a[0] * b[2];
		n[2] = a[0] * b[1] - a[1] * b[0];
		normalize(n, 3);
		if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 0.5f)
		{
			n[0] = n[2] = 0;
			n[1] = 1;
		}
		for (int v = 0; v < 3; ++v)
		{
			const float *given = out[i + v].norm;
			if (!(given[0] * given[0] + given[1] * given[1] + given[2] * given[2] > 1e-12f))
				memcpy(out[i + v].norm, n, sizeof(n));
		}
	}
}

void ModelRig::readClips(const cgltf_data *data)
{
	for (size_t i = 0; i < data->animations_count; ++i)
	{
		const cgltf_animation &src = data->animations[i];
		Clip clip;
		clip.name = named(src.name, "clip", (int)i + 1);
		float start = 0, end = 0;

		for (size_t c = 0; c < src.channels_count; ++c)
		{
			const cgltf_animation_channel &from = src.channels[c];
			const bool moves = from.target_path == cgltf_animation_path_type_translation ||
			                   from.target_path == cgltf_animation_path_type_rotation ||
			                   from.target_path == cgltf_animation_path_type_scale;
			if (!from.target_node || !moves)
				continue;

			Channel channel;
			channel.node = (int)cgltf_node_index(data, from.target_node);
			channel.path = from.target_path;
			channel.step = from.sampler->interpolation;
			channel.width = from.target_path == cgltf_animation_path_type_rotation ? 4 : 3;
			channel.times = floatsOf(from.sampler->input);
			channel.values = floatsOf(from.sampler->output);

			const size_t per = channel.width * (channel.step == cgltf_interpolation_type_cubic_spline ? 3 : 1);
			if (channel.times.empty() || channel.values.size() < channel.times.size() * per)
				continue;

			if (clip.channels.empty() || channel.times.front() < start)
				start = channel.times.front();
			end = std::max(end, channel.times.back());
			clip.channels.push_back(channel);
		}

		if (clip.channels.empty())
			continue;
		for (size_t c = 0; c < clip.channels.size(); ++c)
			for (size_t t = 0; t < clip.channels[c].times.size(); ++t)
				clip.channels[c].times[t] -= start;
		clip.length = end - start;
		clips.push_back(clip);
	}
}

static void sample(const std::vector<float> &times, const std::vector<float> &values,
                   int step, int width, float at, float out[4])
{
	const bool cubic = step == cgltf_interpolation_type_cubic_spline;
	const size_t per = width * (cubic ? 3 : 1);
	const size_t middle = cubic ? width : 0;
	const size_t next = std::upper_bound(times.begin(), times.end(), at) - times.begin();

	if (next == 0 || next == times.size() || step == cgltf_interpolation_type_step)
	{
		const size_t key = next ? next - 1 : 0;
		memcpy(out, &values[key * per + middle], width * sizeof(float));
		if (width == 4)
			normalize(out, 4);
		return;
	}

	const float *a = &values[(next - 1) * per];
	const float *b = &values[next * per];
	const float span = times[next] - times[next - 1];
	const float t = span > 0 ? (at - times[next - 1]) / span : 0;

	if (cubic)
	{
		const float t2 = t * t, t3 = t2 * t;
		for (int k = 0; k < width; ++k)
			out[k] = (2 * t3 - 3 * t2 + 1) * a[width + k] + (t3 - 2 * t2 + t) * span * a[width * 2 + k] +
			         (-2 * t3 + 3 * t2) * b[width + k] + (t3 - t2) * span * b[k];
		if (width == 4)
			normalize(out, 4);
	}
	else if (width == 4)
		slerp(out, a, b, t);
	else
		for (int k = 0; k < width; ++k)
			out[k] = a[k] + (b[k] - a[k]) * t;
}

std::vector<bool> ModelRig::movingVertices() const
{
	std::vector<bool> moved(nodes.size());
	for (size_t i = 0; i < clips.size(); ++i)
		for (size_t c = 0; c < clips[i].channels.size(); ++c)
		{
			const Channel &channel = clips[i].channels[c];
			const Node &node = nodes[channel.node];
			const float *rest = channel.path == cgltf_animation_path_type_rotation ? node.r :
			                    channel.path == cgltf_animation_path_type_scale ? node.s : node.t;
			const bool cubic = channel.step == cgltf_interpolation_type_cubic_spline;
			const size_t per = channel.width * (cubic ? 3 : 1);
			const size_t middle = cubic ? channel.width : 0;

			bool away = node.hasMatrix;
			for (size_t key = 0; !away && key < channel.times.size(); ++key)
				for (int k = 0; k < channel.width; ++k)
					away = away || fabsf(channel.values[key * per + middle + k] - rest[k]) > 1e-4f;
			if (away)
				moved[channel.node] = true;
		}

	for (size_t i = 0; i < order.size(); ++i)
		if (nodes[order[i]].parent >= 0 && moved[nodes[order[i]].parent])
			moved[order[i]] = true;

	std::vector<bool> out(vertices.size());
	for (size_t i = 0; i < vertices.size(); ++i)
	{
		const Vertex &v = vertices[i];
		bool moves = v.skin < 0 && moved[v.node];
		for (int k = 0; v.skin >= 0 && k < 4; ++k)
			moves = moves || (v.weights[k] > 0 && moved[skins[v.skin].joints[v.joints[k]]]);
		out[i] = moves;
	}
	return out;
}

void ModelRig::pose(int clip, float seconds, std::vector<float> &out) const
{
	std::vector<Node> posed(nodes);
	if (clip >= 0 && clip < (int)clips.size())
	{
		const std::vector<Channel> &channels = clips[clip].channels;
		for (size_t i = 0; i < channels.size(); ++i)
		{
			const Channel &c = channels[i];
			Node &node = posed[c.node];
			float *target = c.path == cgltf_animation_path_type_rotation ? node.r :
			                c.path == cgltf_animation_path_type_scale ? node.s : node.t;
			node.hasMatrix = false;
			float value[4];
			sample(c.times, c.values, c.step, c.width, seconds, value);
			memcpy(target, value, c.width * sizeof(float));
		}
	}

	std::vector<float> world(nodes.size() * 16);
	for (size_t i = 0; i < order.size(); ++i)
	{
		const Node &node = posed[order[i]];
		float *mat = &world[order[i] * 16];
		if (node.hasMatrix)
			memcpy(mat, node.matrix, sizeof(node.matrix));
		else
			compose(mat, node.t, node.r, node.s);
		if (node.parent >= 0)
			multiply(mat, &world[node.parent * 16], mat);
	}

	std::vector<std::vector<float> > bones(skins.size());
	for (size_t s = 0; s < skins.size(); ++s)
	{
		bones[s].resize(skins[s].joints.size() * 16);
		for (size_t j = 0; j < skins[s].joints.size(); ++j)
			multiply(&bones[s][j * 16], &world[skins[s].joints[j] * 16], &skins[s].inverse[j * 16]);
	}

	out.resize(vertices.size() * 8);
	for (size_t i = 0; i < vertices.size(); ++i)
	{
		const Vertex &v = vertices[i];
		const float *m = &world[v.node * 16];
		float blended[16];
		if (v.skin >= 0)
		{
			memset(blended, 0, sizeof(blended));
			for (int k = 0; k < 4; ++k)
			{
				if (v.weights[k] == 0)
					continue;
				const float *bone = &bones[v.skin][v.joints[k] * 16];
				for (int e = 0; e < 16; ++e)
					blended[e] += v.weights[k] * bone[e];
			}
			m = blended;
		}

		float *to = &out[i * 8];
		for (int r = 0; r < 3; ++r)
		{
			to[r] = m[r] * v.pos[0] + m[4 + r] * v.pos[1] + m[8 + r] * v.pos[2] + m[12 + r];
			to[3 + r] = m[r] * v.norm[0] + m[4 + r] * v.norm[1] + m[8 + r] * v.norm[2];
		}
		normalize(to + 3, 3);
		to[6] = v.uv[0];
		to[7] = v.uv[1];
	}
}
