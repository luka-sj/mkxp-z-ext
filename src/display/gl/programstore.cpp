/*
** programstore.cpp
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

#include "programstore.h"

#include "config.h"
#include "sharedstate.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#endif

#ifndef GL_PROGRAM_BINARY_LENGTH
#define GL_PROGRAM_BINARY_LENGTH 0x8741
#endif
#ifndef GL_NUM_PROGRAM_BINARY_FORMATS
#define GL_NUM_PROGRAM_BINARY_FORMATS 0x87FE
#endif

namespace
{
	std::string storePath;
	bool storeEnabled = false;

	const char MAGIC[4] = { 'M', 'K', 'P', 'B' };
	const uint32_t VERSION = 1;
	const uint32_t MAX_SIZE = 64u << 20;

	struct Keys
	{
		uint64_t file;
		uint64_t check;
	};

	uint64_t mix(uint64_t hash, const std::string &text)
	{
		for (size_t i = 0; i < text.size(); ++i)
		{
			hash ^= (unsigned char) text[i];
			hash *= 1099511628211ULL;
		}
		hash ^= 0xff;
		hash *= 1099511628211ULL;
		return hash;
	}

	std::string driver()
	{
		static const GLenum names[] = { GL_VENDOR, GL_RENDERER, GL_VERSION, GL_SHADING_LANGUAGE_VERSION };
		std::string id;
		for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
		{
			const GLubyte *text = gl.GetString(names[i]);
			if (text)
				id += (const char *) text;
			id += '\n';
		}
		return id;
	}

	bool usable()
	{
		static int state = -1;
		if (state < 0)
		{
			GLint formats = 0;
			if (storeEnabled && gl.GetProgramBinary && gl.ProgramBinary)
				gl.GetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
			state = formats > 0 ? 1 : 0;
		}
		return state == 1;
	}

	Keys keys(const std::string &vert, const std::string &frag)
	{
		static const std::string id = driver();
		Keys result;
		result.file = mix(mix(mix(14695981039346656037ULL, id), vert), frag);
		result.check = mix(mix(mix(0x9e3779b97f4a7c15ULL, frag), vert), id);
		return result;
	}

	std::string directory()
	{
		return storePath + "/shaders";
	}

	std::string pathFor(uint64_t key)
	{
		char name[32];
		snprintf(name, sizeof(name), "/%016llx.bin", (unsigned long long) key);
		return directory() + name;
	}

	void makeDirectory(const std::string &path)
	{
#ifdef _WIN32
		_mkdir(path.c_str());
#else
		mkdir(path.c_str(), 0755);
#endif
	}
}

void ProgramStore::configure(const std::string &dataPath, bool enabled)
{
	storePath = dataPath;
	storeEnabled = enabled && !dataPath.empty();
}

bool ProgramStore::load(GLuint program, const std::string &vert, const std::string &frag)
{
	if (!usable())
		return false;

	const Keys key = keys(vert, frag);
	const std::string path = pathFor(key.file);
	FILE *file = fopen(path.c_str(), "rb");
	if (!file)
		return false;

	char magic[4];
	uint32_t version = 0, format = 0, size = 0;
	uint64_t check = 0;
	std::vector<char> binary;
	bool ok = fread(magic, 1, 4, file) == 4 && memcmp(magic, MAGIC, 4) == 0 &&
	          fread(&version, sizeof(version), 1, file) == 1 && version == VERSION &&
	          fread(&check, sizeof(check), 1, file) == 1 && check == key.check &&
	          fread(&format, sizeof(format), 1, file) == 1 &&
	          fread(&size, sizeof(size), 1, file) == 1 && size > 0 && size <= MAX_SIZE;
	if (ok)
	{
		binary.resize(size);
		ok = fread(binary.data(), 1, size, file) == size;
	}
	fclose(file);

	if (!ok)
	{
		remove(path.c_str());
		return false;
	}

	gl.ProgramBinary(program, (GLenum) format, binary.data(), (GLsizei) size);

	GLint linked = 0;
	gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
	if (!linked)
		remove(path.c_str());

	return linked != 0;
}

void ProgramStore::save(GLuint program, const std::string &vert, const std::string &frag)
{
	if (!usable())
		return;

	GLint length = 0;
	gl.GetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
	if (length <= 0 || (uint32_t) length > MAX_SIZE)
		return;

	std::vector<char> binary(length);
	GLsizei written = 0;
	GLenum format = 0;
	gl.GetProgramBinary(program, length, &written, &format, binary.data());
	if (written <= 0)
		return;

	const Keys key = keys(vert, frag);
	makeDirectory(directory());
	const std::string path = pathFor(key.file);
	const std::string temp = path + ".tmp";
	FILE *file = fopen(temp.c_str(), "wb");
	if (!file)
		return;

	const uint32_t formatOut = format, sizeOut = (uint32_t) written;
	bool ok = fwrite(MAGIC, 1, 4, file) == 4 &&
	          fwrite(&VERSION, sizeof(VERSION), 1, file) == 1 &&
	          fwrite(&key.check, sizeof(key.check), 1, file) == 1 &&
	          fwrite(&formatOut, sizeof(formatOut), 1, file) == 1 &&
	          fwrite(&sizeOut, sizeof(sizeOut), 1, file) == 1 &&
	          fwrite(binary.data(), 1, sizeOut, file) == sizeOut;
	ok = fclose(file) == 0 && ok;

	if (!ok || rename(temp.c_str(), path.c_str()) != 0)
		remove(temp.c_str());
}
