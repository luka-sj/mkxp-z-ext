/*
** gl-thread.h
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

#ifndef GLTHREAD_H
#define GLTHREAD_H

#include <SDL_video.h>

/* Runs every call made through `gl` on a thread of its own, so the caller only queues it. */
namespace GLThread
{
	void start(SDL_Window *window, SDL_GLContext context);
	void stop();
	bool active();

	void swap(SDL_Window *window);
	void finish();

	void releaseContext();
	void acquireContext();
}

#endif // GLTHREAD_H
