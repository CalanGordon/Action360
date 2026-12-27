// Vectors and matrices for the game: plain C, so the build's own machine runs the same arithmetic as the console.
// A matrix is column-major, a column after another, as GLSL reads a mat4 from constants (xsdk's samples/cube).
#ifndef VECMATH_H
#define VECMATH_H

#include <math.h>

typedef struct {
	float x;
	float y;
	float z;
} Vec3;

typedef struct {
	float m[16];
} Mat4;

static inline Vec3 vec3(float x, float y, float z)
{
	return (Vec3){ x, y, z };
}

static inline Vec3 vec3_add(Vec3 a, Vec3 b)
{
	return (Vec3){ a.x + b.x, a.y + b.y, a.z + b.z };
}

static inline Vec3 vec3_sub(Vec3 a, Vec3 b)
{
	return (Vec3){ a.x - b.x, a.y - b.y, a.z - b.z };
}

static inline Vec3 vec3_scale(Vec3 a, float s)
{
	return (Vec3){ a.x * s, a.y * s, a.z * s };
}

static inline float vec3_dot(Vec3 a, Vec3 b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline Vec3 vec3_cross(Vec3 a, Vec3 b)
{
	return (Vec3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

static inline float vec3_length(Vec3 a)
{
	return sqrtf(vec3_dot(a, a));
}

static inline Vec3 vec3_normalize(Vec3 a)
{
	const float length = vec3_length(a);
	return length > 0.0f ? vec3_scale(a, 1.0f / length) : a;
}

// a times b: b's turn first, then a's.
static inline Mat4 mat4_multiply(const Mat4 *a, const Mat4 *b)
{
	Mat4 product;
	for (int column = 0; column < 4; column++) {
		for (int row = 0; row < 4; row++) {
			float sum = 0.0f;
			for (int k = 0; k < 4; k++)
				sum += a->m[k * 4 + row] * b->m[column * 4 + k];
			product.m[column * 4 + row] = sum;
		}
	}
	return product;
}

// Perspective as the console takes clip space: the eye looks down -z, y is up, and depth runs from 0 at near_z to 1 at
// far_z (xsdk's samples/cube, cube_matrix).
static inline Mat4 mat4_perspective(float field_of_view, float aspect, float near_z, float far_z)
{
	const float f = 1.0f / tanf(field_of_view / 2.0f);
	const float fz = far_z / (near_z - far_z);
	return (Mat4){ { f / aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, fz, -1, 0, 0, near_z * fz, 0 } };
}

// The world as seen from eye looking along forward, a unit vector not straight up or down; y is up.
static inline Mat4 mat4_look(Vec3 eye, Vec3 forward)
{
	const Vec3 right = vec3_normalize(vec3_cross(forward, vec3(0.0f, 1.0f, 0.0f)));
	const Vec3 up = vec3_cross(right, forward);
	return (Mat4){ { right.x, up.x, -forward.x, 0, right.y, up.y, -forward.y, 0, right.z, up.z, -forward.z, 0,
		-vec3_dot(right, eye), -vec3_dot(up, eye), vec3_dot(forward, eye), 1 } };
}

#endif
