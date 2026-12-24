/*
** programstore.h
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

#ifndef PROGRAMSTORE_H
#define PROGRAMSTORE_H

#include "gl-fun.h"

#include <string>

/* Keeps linked shader programs on disk between runs, keyed by their sources and the driver. */
namespace ProgramStore
{
	void configure(const std::string &dataPath, bool enabled);
	bool load(GLuint program, const std::string &vert, const std::string &frag);
	void save(GLuint program, const std::string &vert, const std::string &frag);
}

#endif // PROGRAMSTORE_H
