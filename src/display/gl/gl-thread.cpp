/*
** gl-thread.cpp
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

#include "gl-thread.h"
#include "gl-fun.h"

#include <SDL_mutex.h>
#include <SDL_thread.h>

#include <deque>
#include <new>
#include <type_traits>
#include <vector>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace
{

struct Record
{
	void (*run)(void *);
	uint64_t words;
};

typedef std::vector<uint64_t> Chunk;
typedef const GLubyte *GLstring;

const size_t chunkWords = 8192;

GLFunctions real;
SDL_Window *window = 0;
SDL_GLContext context = 0;
SDL_Thread *thread = 0;
SDL_mutex *lock = 0;
SDL_cond *wake = 0;
SDL_cond *idle = 0;
bool running = false;
bool quit = false;

Chunk *current = 0;
std::deque<Chunk *> queued;
std::vector<Chunk *> spare;
size_t pending = 0;
int swaps = 0;

void submit()
{
	if (!current || current->empty())
		return;

	SDL_LockMutex(lock);
	queued.push_back(current);
	++pending;
	SDL_CondSignal(wake);
	SDL_UnlockMutex(lock);

	current = 0;
}

void drain()
{
	submit();

	SDL_LockMutex(lock);
	while (pending > 0)
		SDL_CondWait(idle, lock);
	SDL_UnlockMutex(lock);
}

Chunk *freshChunk(size_t words)
{
	Chunk *chunk = 0;

	SDL_LockMutex(lock);
	if (!spare.empty())
	{
		chunk = spare.back();
		spare.pop_back();
	}
	SDL_UnlockMutex(lock);

	if (!chunk)
		chunk = new Chunk();

	chunk->reserve(words > chunkWords ? words : chunkWords);
	return chunk;
}

template<typename F>
void runCall(void *held)
{
	(*static_cast<F *>(held))();
}

/* A queued call is copied byte for byte, so it may only hold plain values. */
template<typename F>
void push(const F &call)
{
	static_assert(std::is_trivially_destructible<F>::value, "queued calls hold plain values");

	const size_t words = (sizeof(Record) + sizeof(F) + 7) / 8;

	if (current && current->size() + words > current->capacity())
		submit();
	if (!current)
		current = freshChunk(words);

	const size_t at = current->size();
	current->resize(at + words);

	Record *record = reinterpret_cast<Record *>(&(*current)[at]);
	record->run = &runCall<F>;
	record->words = words;
	new (record + 1) F(call);
}

void *keep(const void *data, size_t bytes)
{
	void *copy = malloc(bytes ? bytes : 1);
	if (data && bytes)
		memcpy(copy, data, bytes);
	return copy;
}

const GLsizei reserveSize = 32;

struct Reserve
{
	std::vector<GLuint> names;
	bool refilling;
};

Reserve textureNames;
Reserve bufferNames;
Reserve framebufferNames;
Reserve vertexArrayNames;

template<typename Gen>
void refill(Reserve &reserve, Gen gen)
{
	GLuint made[reserveSize];
	gen(reserveSize, made);

	SDL_LockMutex(lock);
	reserve.names.insert(reserve.names.end(), made, made + reserveSize);
	reserve.refilling = false;
	SDL_UnlockMutex(lock);
}

void refillTextures() { refill(textureNames, real.GenTextures); }
void refillBuffers() { refill(bufferNames, real.GenBuffers); }
void refillFramebuffers() { refill(framebufferNames, real.GenFramebuffers); }
void refillVertexArrays() { refill(vertexArrayNames, real.GenVertexArrays); }

bool takeNames(Reserve &reserve, GLsizei n, GLuint *out, bool &wantsRefill)
{
	SDL_LockMutex(lock);
	const bool enough = n > 0 && reserve.names.size() >= (size_t) n;
	if (enough)
	{
		for (GLsizei i = 0; i < n; ++i)
		{
			out[i] = reserve.names.back();
			reserve.names.pop_back();
		}
	}
	wantsRefill = !reserve.refilling && reserve.names.size() < (size_t) reserveSize;
	if (wantsRefill)
		reserve.refilling = true;
	SDL_UnlockMutex(lock);
	return enough;
}

int work(void *)
{
	SDL_GL_MakeCurrent(window, context);

	SDL_LockMutex(lock);
	running = true;
	SDL_CondBroadcast(idle);

	for (;;)
	{
		while (queued.empty() && !quit)
			SDL_CondWait(wake, lock);
		if (queued.empty())
			break;

		Chunk *chunk = queued.front();
		queued.pop_front();
		SDL_UnlockMutex(lock);

		for (size_t at = 0; at < chunk->size();)
		{
			Record *record = reinterpret_cast<Record *>(&(*chunk)[at]);
			record->run(record + 1);
			at += (size_t) record->words;
		}
		chunk->clear();

		SDL_LockMutex(lock);
		spare.push_back(chunk);
		--pending;
		SDL_CondBroadcast(idle);
	}

	SDL_UnlockMutex(lock);
	SDL_GL_MakeCurrent(window, 0);

	return 0;
}

#define Q0(name) \
	void APIENTRY q##name() { push([] { real.name(); }); }
#define Q1(name, A) \
	void APIENTRY q##name(A a) { push([=] { real.name(a); }); }
#define Q2(name, A, B) \
	void APIENTRY q##name(A a, B b) { push([=] { real.name(a, b); }); }
#define Q3(name, A, B, C) \
	void APIENTRY q##name(A a, B b, C c) { push([=] { real.name(a, b, c); }); }
#define Q4(name, A, B, C, D) \
	void APIENTRY q##name(A a, B b, C c, D d) { push([=] { real.name(a, b, c, d); }); }
#define Q5(name, A, B, C, D, E) \
	void APIENTRY q##name(A a, B b, C c, D d, E e) { push([=] { real.name(a, b, c, d, e); }); }
#define Q6(name, A, B, C, D, E, F) \
	void APIENTRY q##name(A a, B b, C c, D d, E e, F f) { push([=] { real.name(a, b, c, d, e, f); }); }
#define Q10(name, A, B, C, D, E, F, G, H, I, J) \
	void APIENTRY q##name(A a, B b, C c, D d, E e, F f, G g, H h, I i, J j) \
	{ push([=] { real.name(a, b, c, d, e, f, g, h, i, j); }); }

/* These hand out names made ahead, and wait for the queue only when none are left. */
#define RESERVED(name, reserve, refiller) \
	void APIENTRY q##name(GLsizei n, GLuint *names) \
	{ \
		bool wantsRefill = false; \
		const bool taken = takeNames(reserve, n, names, wantsRefill); \
		if (wantsRefill) \
			push([] { refiller(); }); \
		if (taken) \
			return; \
		push([=] { real.name(n, names); }); \
		drain(); \
	}

/* These hand memory of the caller to the driver or read from it, so they wait for the call to run. */
#define S2(name, A, B) \
	void APIENTRY q##name(A a, B b) { push([=] { real.name(a, b); }); drain(); }
#define S3(name, A, B, C) \
	void APIENTRY q##name(A a, B b, C c) { push([=] { real.name(a, b, c); }); drain(); }
#define S4(name, A, B, C, D) \
	void APIENTRY q##name(A a, B b, C c, D d) { push([=] { real.name(a, b, c, d); }); drain(); }
#define S5(name, A, B, C, D, E) \
	void APIENTRY q##name(A a, B b, C c, D d, E e) { push([=] { real.name(a, b, c, d, e); }); drain(); }
#define S7(name, A, B, C, D, E, F, G) \
	void APIENTRY q##name(A a, B b, C c, D d, E e, F f, G g) \
	{ push([=] { real.name(a, b, c, d, e, f, g); }); drain(); }

#define R0(type, name) \
	type APIENTRY q##name() \
	{ type result = type(); type *out = &result; push([=] { *out = real.name(); }); drain(); return result; }
#define R1(type, name, A) \
	type APIENTRY q##name(A a) \
	{ type result = type(); type *out = &result; push([=] { *out = real.name(a); }); drain(); return result; }
#define R2(type, name, A, B) \
	type APIENTRY q##name(A a, B b) \
	{ type result = type(); type *out = &result; push([=] { *out = real.name(a, b); }); drain(); return result; }

#define NAMES(name) \
	void APIENTRY q##name(GLsizei n, const GLuint *names) \
	{ \
		GLuint *copy = static_cast<GLuint *>(keep(names, (n > 0 ? n : 0) * sizeof(GLuint))); \
		push([=] { real.name(n, copy); free(copy); }); \
	}

R0(GLenum, GetError)
Q4(ClearColor, GLclampf, GLclampf, GLclampf, GLclampf)
Q1(Clear, GLbitfield)
R1(GLstring, GetString, GLenum)
S2(GetIntegerv, GLenum, GLint *)
Q2(PixelStorei, GLenum, GLint)
S7(ReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, GLvoid *)
Q1(Enable, GLenum)
Q1(Disable, GLenum)
Q4(Scissor, GLint, GLint, GLsizei, GLsizei)
Q4(Viewport, GLint, GLint, GLsizei, GLsizei)
Q2(BlendFunc, GLenum, GLenum)
Q4(BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum)
Q1(BlendEquation, GLenum)
Q4(DrawElements, GLenum, GLsizei, GLenum, const GLvoid *)
Q3(DrawArrays, GLenum, GLint, GLsizei)
Q1(DepthFunc, GLenum)
Q1(DepthMask, GLboolean)
Q1(CullFace, GLenum)

RESERVED(GenTextures, textureNames, refillTextures)
NAMES(DeleteTextures)
Q2(BindTexture, GLenum, GLuint)
Q3(TexParameteri, GLenum, GLenum, GLint)
Q1(ActiveTexture, GLenum)
Q1(GenerateMipmap, GLenum)
Q1(GenerateTextureMipmap, GLuint)

void APIENTRY qTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height,
                          GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
	push([=] { real.TexImage2D(target, level, internalformat, width, height, border, format, type, pixels); });
	if (pixels)
		drain();
}

void APIENTRY qTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width,
                             GLsizei height, GLenum format, GLenum type, const GLvoid *pixels)
{
	push([=] { real.TexSubImage2D(target, level, xoffset, yoffset, width, height, format, type, pixels); });
	drain();
}

S2(DebugMessageCallback, _GLDEBUGPROC, const void *)
S2(StringMarker, GLsizei, const GLvoid *)

RESERVED(GenBuffers, bufferNames, refillBuffers)
NAMES(DeleteBuffers)
Q2(BindBuffer, GLenum, GLuint)

void APIENTRY qBufferData(GLenum target, GLsizeiptr size, const GLvoid *data, GLenum usage)
{
	if (!data)
	{
		push([=] { real.BufferData(target, size, 0, usage); });
		return;
	}

	void *copy = keep(data, (size_t) size);
	push([=] { real.BufferData(target, size, copy, usage); free(copy); });
}

void APIENTRY qBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const GLvoid *data)
{
	void *copy = keep(data, (size_t) size);
	push([=] { real.BufferSubData(target, offset, size, copy); free(copy); });
}

R1(GLuint, CreateShader, GLenum)
Q1(DeleteShader, GLuint)
S4(ShaderSource, GLuint, GLsizei, const GLchar *const *, const GLint *)
Q1(CompileShader, GLuint)
Q2(AttachShader, GLuint, GLuint)
S3(GetShaderiv, GLuint, GLenum, GLint *)
S4(GetShaderInfoLog, GLuint, GLsizei, GLsizei *, GLchar *)

R0(GLuint, CreateProgram)
Q1(DeleteProgram, GLuint)
Q1(UseProgram, GLuint)
Q1(LinkProgram, GLuint)
S3(GetProgramiv, GLuint, GLenum, GLint *)
S4(GetProgramInfoLog, GLuint, GLsizei, GLsizei *, GLchar *)

R2(GLint, GetUniformLocation, GLuint, const GLchar *)
Q2(Uniform1f, GLint, GLfloat)
Q3(Uniform2f, GLint, GLfloat, GLfloat)
Q4(Uniform3f, GLint, GLfloat, GLfloat, GLfloat)
Q5(Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat)
Q2(Uniform1i, GLint, GLint)

void APIENTRY qUniform1iv(GLint location, GLsizei count, const GLint *value)
{
	GLint *copy = static_cast<GLint *>(keep(value, (count > 0 ? count : 0) * sizeof(GLint)));
	push([=] { real.Uniform1iv(location, count, copy); free(copy); });
}

struct Matrix
{
	GLfloat cells[16];
};

void APIENTRY qUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value)
{
	if (count == 1)
	{
		Matrix matrix;
		memcpy(matrix.cells, value, sizeof(matrix.cells));
		push([=] { real.UniformMatrix4fv(location, 1, transpose, matrix.cells); });
		return;
	}

	GLfloat *copy = static_cast<GLfloat *>(keep(value, (count > 0 ? count : 0) * 16 * sizeof(GLfloat)));
	push([=] { real.UniformMatrix4fv(location, count, transpose, copy); free(copy); });
}

S3(BindAttribLocation, GLuint, GLuint, const GLchar *)
Q1(EnableVertexAttribArray, GLuint)
Q1(DisableVertexAttribArray, GLuint)
Q6(VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const GLvoid *)

Q0(ReleaseShaderCompiler)

RESERVED(GenFramebuffers, framebufferNames, refillFramebuffers)
NAMES(DeleteFramebuffers)
Q2(BindFramebuffer, GLenum, GLuint)
Q5(FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)

S2(GenRenderbuffers, GLsizei, GLuint *)
NAMES(DeleteRenderbuffers)
Q2(BindRenderbuffer, GLenum, GLuint)
Q4(RenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei)
Q4(FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint)

Q10(BlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)

RESERVED(GenVertexArrays, vertexArrayNames, refillVertexArrays)
NAMES(DeleteVertexArrays)
Q1(BindVertexArray, GLuint)

S5(GetProgramBinary, GLuint, GLsizei, GLsizei *, GLenum *, void *)
S4(ProgramBinary, GLuint, GLenum, const void *, GLsizei)

}

void GLThread::start(SDL_Window *win, SDL_GLContext ctx)
{
	if (thread)
		return;

	window = win;
	context = ctx;
	real = gl;
	quit = false;
	running = false;

	lock = SDL_CreateMutex();
	wake = SDL_CreateCond();
	idle = SDL_CreateCond();

	SDL_GL_MakeCurrent(win, 0);
	thread = SDL_CreateThread(work, "gl", 0);

	if (!thread)
	{
		SDL_GL_MakeCurrent(win, ctx);
		return;
	}

	SDL_LockMutex(lock);
	while (!running)
		SDL_CondWait(idle, lock);
	SDL_UnlockMutex(lock);

#define GL_FUN(name, type) if (real.name) gl.name = q##name;
	GL_20_FUN
	GL_ES_FUN
	GL_FBO_FUN
	GL_FBO_BLIT_FUN
	GL_VAO_FUN
	GL_DEBUG_KHR_FUN
	GL_GREMEMDY_FUN
	GL_PROGRAM_BINARY_FUN
#undef GL_FUN
}

void GLThread::stop()
{
	if (!thread)
		return;

	drain();

	SDL_LockMutex(lock);
	quit = true;
	SDL_CondSignal(wake);
	SDL_UnlockMutex(lock);

	SDL_WaitThread(thread, 0);
	thread = 0;
	running = false;

	gl = real;
	SDL_GL_MakeCurrent(window, context);
}

bool GLThread::active()
{
	return thread != 0;
}

/* Waits for the frame before this one to reach the screen, so the caller is never more than one frame ahead. */
void GLThread::swap(SDL_Window *win)
{
	if (!thread)
	{
		SDL_GL_SwapWindow(win);
		return;
	}

	SDL_LockMutex(lock);
	while (swaps > 0)
		SDL_CondWait(idle, lock);
	++swaps;
	SDL_UnlockMutex(lock);

	push([=] {
		SDL_GL_SwapWindow(win);

		SDL_LockMutex(lock);
		--swaps;
		SDL_CondBroadcast(idle);
		SDL_UnlockMutex(lock);
	});
	submit();
}

void GLThread::finish()
{
	if (thread)
		drain();
}

void GLThread::releaseContext()
{
	if (!thread)
		return;

	push([] { SDL_GL_MakeCurrent(window, 0); });
	drain();
}

void GLThread::acquireContext()
{
	if (!thread)
		return;

	push([] { SDL_GL_MakeCurrent(window, context); });
	drain();
}
