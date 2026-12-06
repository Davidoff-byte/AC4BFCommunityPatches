#include "HookMath.h"

namespace HookMath
{
	float __fastcall Sign(float val)
	{
		if (val > 0.0f)
		{
			return 1.0f;
		}

		return -1.0f;
	}

	Quaternion __fastcall EulerAnglesToQuaternion(float Heading, float Attitude, float Bank)
	{
		float c1 = (float)cos((Heading / 2.0f) * PI / 180.0f);
		float c2 = (float)cos((Attitude / 2.0f) * PI / 180.0f);
		float c3 = (float)cos((Bank / 2.0f) * PI / 180.0f);
		float s1 = (float)sin((Heading / 2.0f) * PI / 180.0f);
		float s2 = (float)sin((Attitude / 2.0f) * PI / 180.0f);
		float s3 = (float)sin((Bank / 2.0f) * PI / 180.0f);
		Quaternion newQuat = {};
		newQuat.w = c1 * c2 * c3 - s1 * s2 * s3;
		newQuat.x = s1 * s2 * c3 + c1 * c2 * s3;
		newQuat.y = s1 * c2 * c3 + c1 * s2 * s3;
		newQuat.z = c1 * s2 * c3 - s1 * c2 * s3;
		return newQuat;
	}

	float __fastcall QuatDotProduct(Quaternion qa, Quaternion qb)
	{
		return qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z;
	}

	float __fastcall lerp(float a, float b, double t)
	{
		return (float)((1.0 - t) * a + b * t);
	}

	Quaternion __fastcall slerp(Quaternion qa, Quaternion qb, double t)
	{
		Quaternion qm = {};
		double cosHalfTheta = QuatDotProduct(qa, qb);

		if (cosHalfTheta < 0.0)
		{
			qa.x = -qa.x;
			qa.y = -qa.y;
			qa.z = -qa.z;
			qa.w = -qa.w;
		}

		cosHalfTheta = qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z;

		if (fabs(cosHalfTheta) >= 1.0) {
			qm.w = qa.w; qm.x = qa.x; qm.y = qa.y; qm.z = qa.z;
			return qm;
		}

		double halfTheta = acos(cosHalfTheta);
		double sinHalfTheta = sqrt(1.0 - cosHalfTheta * cosHalfTheta);

		if (fabs(sinHalfTheta) < 0.001) {
			qm.w = (qa.w * 0.5f + qb.w * 0.5f);
			qm.x = (qa.x * 0.5f + qb.x * 0.5f);
			qm.y = (qa.y * 0.5f + qb.y * 0.5f);
			qm.z = (qa.z * 0.5f + qb.z * 0.5f);
			return qm;
		}

		float ratioA = (float)(sin((1 - t) * halfTheta) / sinHalfTheta);
		float ratioB = (float)(sin(t * halfTheta) / sinHalfTheta);

		qm.w = (qa.w * ratioA + qb.w * ratioB);
		qm.x = (qa.x * ratioA + qb.x * ratioB);
		qm.y = (qa.y * ratioA + qb.y * ratioB);
		qm.z = (qa.z * ratioA + qb.z * ratioB);

		return qm;
	}

	Vector3 __fastcall vlerp(Vector3 va, Vector3 vb, double t)
	{
		Vector3 vm = {};
		vm.x = lerp(va.x, vb.x, t);
		vm.y = lerp(va.y, vb.y, t);
		vm.z = lerp(va.z, vb.z, t);

		return vm;
	}

	Vector4 __fastcall vlerp(Vector4 va, Vector4 vb, double t)
	{
		Vector4 vm = {};
		vm.x = lerp(va.x, vb.x, t);
		vm.y = lerp(va.y, vb.y, t);
		vm.z = lerp(va.z, vb.z, t);
		vm.w = lerp(va.w, vb.w, t);

		return vm;
	}

	Vector3 __fastcall QuaternionToEuler(Quaternion q)
	{
		Vector3 v = {};
		v.x = atan2f(2 * q.y * q.w - 2 * q.x * q.z, 1 - 2 * q.y * q.y - 2 * q.z * q.z);
		v.y = asinf(2 * q.x * q.y + 2 * q.z * q.w);
		v.z = atan2f(2 * q.x * q.w - 2 * q.y * q.z, 1 - 2 * q.x * q.x - 2 * q.z * q.z);

		return v;
	}

	float Modulo(Vector3 in)
	{
		return sqrtf(in.x * in.x + in.y * in.y + in.z * in.z);
	}

	float Modulo(Vector4 in)
	{
		return sqrtf(in.x * in.x + in.y * in.y + in.z * in.z + in.w * in.w);
	}

	float Modulo(Quaternion in)
	{
		return sqrtf(in.x * in.x + in.y * in.y + in.z * in.z + in.w * in.w);
	}

	Vector3 Normalize(Vector3 in)
	{
		return in / Modulo(in);
	}

	Vector4 Normalize(Vector4 in)
	{
		return in / Modulo(in);
	}

	Quaternion Normalize(Quaternion in)
	{
		return in / Modulo(in);
	}

	Vector3 Cross(Vector3 a, Vector3 b)
	{
		Vector3 result = {
			a.y * b.z - a.z * b.y,
			a.z * b.x - a.x * b.z,
			a.x * b.y - a.y * b.x,
		};

		return result;
	}

	Vector4 Cross(Vector4 a, Vector4 b)
	{
		Vector4 result = {
			a.y * b.z - a.z * b.y,
			a.z * b.x - a.x * b.z,
			a.x * b.y - a.y * b.x,
			a.w * b.w
		};

		return result;
	}

	float Dot(Vector3 a, Vector3 b)
	{
		return (a.x * b.x) + (a.y * b.y) + (a.z * b.z);
	}

	float Dot(Vector4 a, Vector4 b)
	{
		return (a.x * b.x) + (a.y * b.y) + (a.z * b.z) + (a.w * b.w);
	}

	Quaternion MakeRotation(float angleDegrees, float axisX, float axisY, float axisZ)
	{
		float angleRad = angleDegrees * (float)PI / 180.0f;
		float halfAngle = angleRad / 2.0f;
		float s = (float)sin(halfAngle);
		return {
			s * axisX,
			s * axisY,
			s * axisZ,
			(float)cos(halfAngle)
		};
	}

	void FromMatrix(Transform* transform, Quaternion* out)
	{
		PosQuat q = {};
		Hook::CallClassMethod<Transform*, PosQuat*, Transform*>(0x0042AC30, &q, transform);
		out->x = q.m_Quat.x;
		out->y = q.m_Quat.y;
		out->z = q.m_Quat.z;
		out->w = q.m_Quat.w;
	}

	void ToMatrix(Quaternion* in, Transform* out)
	{
		Hook::CallClassMethod<Quaternion*, Quaternion*, Transform*>(0x00430E60, in, out);
	}

	bool Invert(const Transform& m, Transform& out)
	{
		float det;

		float a0 = m.M11 * m.M22 - m.M12 * m.M21;
		float a1 = m.M11 * m.M23 - m.M13 * m.M21;
		float a2 = m.M11 * m.M24 - m.M14 * m.M21;
		float a3 = m.M12 * m.M23 - m.M13 * m.M22;
		float a4 = m.M12 * m.M24 - m.M14 * m.M22;
		float a5 = m.M13 * m.M24 - m.M14 * m.M23;

		float b0 = m.M31 * m.M42 - m.M32 * m.M41;
		float b1 = m.M31 * m.M43 - m.M33 * m.M41;
		float b2 = m.M31 * m.M44 - m.M34 * m.M41;
		float b3 = m.M32 * m.M43 - m.M33 * m.M42;
		float b4 = m.M32 * m.M44 - m.M34 * m.M42;
		float b5 = m.M33 * m.M44 - m.M34 * m.M43;

		det = a0 * b5 - a1 * b4 + a2 * b3 + a3 * b2 - a4 * b1 + a5 * b0;

		if (fabsf(det) < 1e-6f)
			return false;

		float invDet = 1.0f / det;

		out.M11 = (+m.M22 * b5 - m.M23 * b4 + m.M24 * b3) * invDet;
		out.M12 = (-m.M12 * b5 + m.M13 * b4 - m.M14 * b3) * invDet;
		out.M13 = (+m.M42 * a5 - m.M43 * a4 + m.M44 * a3) * invDet;
		out.M14 = (-m.M32 * a5 + m.M33 * a4 - m.M34 * a3) * invDet;

		out.M21 = (-m.M21 * b5 + m.M23 * b2 - m.M24 * b1) * invDet;
		out.M22 = (+m.M11 * b5 - m.M13 * b2 + m.M14 * b1) * invDet;
		out.M23 = (-m.M41 * a5 + m.M43 * a2 - m.M44 * a1) * invDet;
		out.M24 = (+m.M31 * a5 - m.M33 * a2 + m.M34 * a1) * invDet;

		out.M31 = (+m.M21 * b4 - m.M22 * b2 + m.M24 * b0) * invDet;
		out.M32 = (-m.M11 * b4 + m.M12 * b2 - m.M14 * b0) * invDet;
		out.M33 = (+m.M41 * a4 - m.M42 * a2 + m.M44 * a0) * invDet;
		out.M34 = (-m.M31 * a4 + m.M32 * a2 - m.M34 * a0) * invDet;

		out.M41 = (-m.M21 * b3 + m.M22 * b1 - m.M23 * b0) * invDet;
		out.M42 = (+m.M11 * b3 - m.M12 * b1 + m.M13 * b0) * invDet;
		out.M43 = (-m.M41 * a3 + m.M42 * a1 - m.M43 * a0) * invDet;
		out.M44 = (+m.M31 * a3 - m.M32 * a1 + m.M33 * a0) * invDet;

		return true;
	}

	Transform Multiply(const Transform& A, const Transform& B)
	{
		Transform C;

		C.M11 = A.M11 * B.M11 + A.M12 * B.M21 + A.M13 * B.M31 + A.M14 * B.M41;
		C.M12 = A.M11 * B.M12 + A.M12 * B.M22 + A.M13 * B.M32 + A.M14 * B.M42;
		C.M13 = A.M11 * B.M13 + A.M12 * B.M23 + A.M13 * B.M33 + A.M14 * B.M43;
		C.M14 = A.M11 * B.M14 + A.M12 * B.M24 + A.M13 * B.M34 + A.M14 * B.M44;

		C.M21 = A.M21 * B.M11 + A.M22 * B.M21 + A.M23 * B.M31 + A.M24 * B.M41;
		C.M22 = A.M21 * B.M12 + A.M22 * B.M22 + A.M23 * B.M32 + A.M24 * B.M42;
		C.M23 = A.M21 * B.M13 + A.M22 * B.M23 + A.M23 * B.M33 + A.M24 * B.M43;
		C.M24 = A.M21 * B.M14 + A.M22 * B.M24 + A.M23 * B.M34 + A.M24 * B.M44;

		C.M31 = A.M31 * B.M11 + A.M32 * B.M21 + A.M33 * B.M31 + A.M34 * B.M41;
		C.M32 = A.M31 * B.M12 + A.M32 * B.M22 + A.M33 * B.M32 + A.M34 * B.M42;
		C.M33 = A.M31 * B.M13 + A.M32 * B.M23 + A.M33 * B.M33 + A.M34 * B.M43;
		C.M34 = A.M31 * B.M14 + A.M32 * B.M24 + A.M33 * B.M34 + A.M34 * B.M44;

		C.M41 = A.M41 * B.M11 + A.M42 * B.M21 + A.M43 * B.M31 + A.M44 * B.M41;
		C.M42 = A.M41 * B.M12 + A.M42 * B.M22 + A.M43 * B.M32 + A.M44 * B.M42;
		C.M43 = A.M41 * B.M13 + A.M42 * B.M23 + A.M43 * B.M33 + A.M44 * B.M43;
		C.M44 = A.M41 * B.M14 + A.M42 * B.M24 + A.M43 * B.M34 + A.M44 * B.M44;

		return C;
	}

	Vector4 operator *(Transform transform, Vector4 vector) {
		Vector4 result = {};
		result.x = transform.M11 * vector.x + transform.M12 * vector.y + transform.M13 * vector.z + transform.M14 * vector.w;
		result.y = transform.M21 * vector.x + transform.M22 * vector.y + transform.M23 * vector.z + transform.M24 * vector.w;
		result.z = transform.M31 * vector.x + transform.M32 * vector.y + transform.M33 * vector.z + transform.M34 * vector.w;
		result.w = transform.M41 * vector.x + transform.M42 * vector.y + transform.M43 * vector.z + transform.M44 * vector.w;

		return result;
	}

	Vector4 operator *(Vector4 vector, Transform transform) {
		Vector4 result = {};
		result.x = vector.x * transform.M11 + vector.y * transform.M21 + vector.z * transform.M31 + vector.w * transform.M41;
		result.y = vector.x * transform.M12 + vector.y * transform.M22 + vector.z * transform.M32 + vector.w * transform.M42;
		result.z = vector.x * transform.M13 + vector.y * transform.M23 + vector.z * transform.M33 + vector.w * transform.M43;
		result.w = vector.x * transform.M14 + vector.y * transform.M24 + vector.z * transform.M34 + vector.w * transform.M44;

		return result;
	}

	Vector4 operator +(Vector4 v, Vector4 vector) {
		Vector4 result = {};
		result.x = v.x + vector.x;
		result.y = v.y + vector.y;
		result.z = v.z + vector.z;
		result.w = v.w + vector.w;

		return result;
	}

	Vector3 operator +(Vector3 v, Vector3 vector) {
		Vector3 result = {};
		result.x = v.x + vector.x;
		result.y = v.y + vector.y;
		result.z = v.z + vector.z;

		return result;
	}

	Vector3 operator -(Vector3 v, Vector3 vector) {
		Vector3 result = {};
		result.x = v.x - vector.x;
		result.y = v.y - vector.y;
		result.z = v.z - vector.z;

		return result;
	}

	Vector4 operator +(Vector4 v, Vector3 vector) {
		Vector4 result = {};
		result.x = v.x + vector.x;
		result.y = v.y + vector.y;
		result.z = v.z + vector.z;
		result.w = v.w + 0.0f;

		return result;
	}

	Vector4 operator -(Vector4 v, Vector4 vector) {
		Vector4 result = {};
		result.x = v.x - vector.x;
		result.y = v.y - vector.y;
		result.z = v.z - vector.z;
		result.w = v.w - vector.w;

		return result;
	}

	Vector4 operator -(Vector4 v, Vector3 vector) {
		Vector4 result = {};
		result.x = v.x - vector.x;
		result.y = v.y - vector.y;
		result.z = v.z - vector.z;

		return result;
	}

	Vector3 operator *(Vector3 v, float scalar) {
		Vector3 result = {};
		result.x = v.x * scalar;
		result.y = v.y * scalar;
		result.z = v.z * scalar;

		return result;
	}

	Vector3 operator *(Vector3 v, Vector3 in) {
		Vector3 result = {};
		result.x = v.x * in.x;
		result.y = v.y * in.y;
		result.z = v.z * in.z;

		return result;
	}

	Vector4 operator *(Vector4 v, float scalar) {
		Vector4 result = {};
		result.x = v.x * scalar;
		result.y = v.y * scalar;
		result.z = v.z * scalar;
		result.w = v.w * scalar;

		return result;
	}

	Vector3 operator /(Vector3 v, float scalar) {
		Vector3 result = {};
		result.x = v.x / scalar;
		result.y = v.y / scalar;
		result.z = v.z / scalar;

		return result;
	}

	Vector4 operator /(Vector4 v, float scalar) {
		Vector4 result = {};
		result.x = v.x / scalar;
		result.y = v.y / scalar;
		result.z = v.z / scalar;
		result.w = v.w / scalar;

		return result;
	}

	Quaternion operator *(Quaternion v, float scalar) {
		Quaternion result = {};
		result.x = v.x * scalar;
		result.y = v.y * scalar;
		result.z = v.z * scalar;
		result.w = v.w * scalar;

		return result;
	}

	Quaternion operator /(Quaternion v, float scalar) {
		Quaternion result = {};
		result.x = v.x / scalar;
		result.y = v.y / scalar;
		result.z = v.z / scalar;
		result.w = v.w / scalar;

		return result;
	}

	Quaternion operator *(Quaternion in, Quaternion other) {
		Quaternion result = {};
		result.x = in.w * other.x + in.x * other.w + in.y * other.z - in.z * other.y;
		result.y = in.w * other.y - in.x * other.z + in.y * other.w + in.z * other.x;
		result.z = in.w * other.z + in.x * other.y - in.y * other.x + in.z * other.w;
		result.w = in.w * other.w - in.x * other.x - in.y * other.y - in.z * other.z;

		return result;
	}

	Vector3 operator *(Quaternion quat, Vector3 vec)
	{
		float num = quat.x * 2.0f;
		float num2 = quat.y * 2.0f;
		float num3 = quat.z * 2.0f;
		float num4 = quat.x * num;
		float num5 = quat.y * num2;
		float num6 = quat.z * num3;
		float num7 = quat.x * num2;
		float num8 = quat.x * num3;
		float num9 = quat.y * num3;
		float num10 = quat.w * num;
		float num11 = quat.w * num2;
		float num12 = quat.w * num3;
		Vector3 result = {};
		result.x = (1.0f - (num5 + num6)) * vec.x + (num7 - num12) * vec.y + (num8 + num11) * vec.z;
		result.y = (num7 + num12) * vec.x + (1.0f - (num4 + num6)) * vec.y + (num9 - num10) * vec.z;
		result.z = (num8 - num11) * vec.x + (num9 + num10) * vec.y + (1.0f - (num4 + num5)) * vec.z;

		return result;
	}

	// Raw float helpers

	namespace
	{
		constexpr float QuatEpsilon = 0.00001f;
	}


	float Dot(const float* a, const float* b)
	{
		return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
	}

	void Cross(const float* a, const float* b, float* result)
	{
		float x = a[1] * b[2] - a[2] * b[1];
		float y = a[2] * b[0] - a[0] * b[2];
		float z = a[0] * b[1] - a[1] * b[0];

		result[0] = x;
		result[1] = y;
		result[2] = z;
	}

	float Length(const float* v)
	{
		return sqrtf(Dot(v, v));
	}

	bool Normalize(float* v)
	{
		float length = Length(v);

		if (length < 1e-6f)
		{
			return false;
		}

		v[0] /= length;
		v[1] /= length;
		v[2] /= length;

		return true;
	}

	void QuatMultiply(const float* a, const float* b, float* result)
	{
		float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
		float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
		float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
		float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];

		result[0] = x;
		result[1] = y;
		result[2] = z;
		result[3] = w;
	}

	void QuatFromAxisAngle(const float* axis, float angle, float* result)
	{
		float s = sinf(angle * 0.5f);

		result[0] = axis[0] * s;
		result[1] = axis[1] * s;
		result[2] = axis[2] * s;
		result[3] = cosf(angle * 0.5f);
	}

	void QuatRotate(const float* q, const float* v, float* result)
	{
		float t[3];
		float u[3] = { q[0], q[1], q[2] };

		Cross(u, v, t);
		t[0] *= 2.0f;
		t[1] *= 2.0f;
		t[2] *= 2.0f;

		float c[3];
		Cross(u, t, c);

		result[0] = v[0] + q[3] * t[0] + c[0];
		result[1] = v[1] + q[3] * t[1] + c[1];
		result[2] = v[2] + q[3] * t[2] + c[2];
	}

	void QuatInverseRotate(const float* q, const float* v, float* result)
	{
		float conjugate[4] = { -q[0], -q[1], -q[2], q[3] };

		QuatRotate(conjugate, v, result);
	}

	void MatrixTransformPoint(const float* matrix, const float* point, float* result)
	{
		for (int i = 0; i < 3; i++)
		{
			result[i] = point[0] * matrix[i] + point[1] * matrix[4 + i] + point[2] * matrix[8 + i] + matrix[12 + i];
		}
	}

	void MatrixInverseRotate(const float* matrix, const float* vector, float* result)
	{
		for (int row = 0; row < 3; row++)
		{
			const float* axis = matrix + row * 4;
			float lengthSquared = Dot(axis, axis);

			if (lengthSquared < 1e-12f)
			{
				result[row] = 0.0f;
			}
			else
			{
				result[row] = Dot(vector, axis) / lengthSquared;
			}
		}
	}


	void Negate(const float* v, float* result)
	{
		result[0] = -v[0];
		result[1] = -v[1];
		result[2] = -v[2];
	}

	void Copy3(const float* v, float* result)
	{
		result[0] = v[0];
		result[1] = v[1];
		result[2] = v[2];
	}

	void QuatNormalize(float* q)
	{
		float length = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);

		if (length < QuatEpsilon)
		{
			q[0] = 0.0f;
			q[1] = 0.0f;
			q[2] = 0.0f;
			q[3] = 1.0f;

			return;
		}

		q[0] /= length;
		q[1] /= length;
		q[2] /= length;
		q[3] /= length;
	}

	float QuatDot(const float* a, const float* b)
	{
		return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	}

	void QuatSlerp(const float* from, const float* to, float t, float* result)
	{
		float target[4] = { to[0], to[1], to[2], to[3] };
		float cosine = QuatDot(from, target);

		if (cosine < 0.0f)
		{
			cosine = -cosine;
			target[0] = -target[0];
			target[1] = -target[1];
			target[2] = -target[2];
			target[3] = -target[3];
		}

		float scaleFrom = 1.0f - t;
		float scaleTo = t;

		if (cosine < 0.9999f)
		{
			float angle = acosf(cosine);
			float sine = sinf(angle);

			scaleFrom = sinf((1.0f - t) * angle) / sine;
			scaleTo = sinf(t * angle) / sine;
		}

		for (int i = 0; i < 4; i++)
		{
			result[i] = from[i] * scaleFrom + target[i] * scaleTo;
		}

		QuatNormalize(result);
	}

	void QuatFromBasis(const float* x, const float* y, const float* z, float* result)
	{
		float m00 = x[0];
		float m10 = x[1];
		float m20 = x[2];
		float m01 = y[0];
		float m11 = y[1];
		float m21 = y[2];
		float m02 = z[0];
		float m12 = z[1];
		float m22 = z[2];
		float trace = m00 + m11 + m22;

		if (trace > 0.0f)
		{
			float s = sqrtf(trace + 1.0f) * 2.0f;

			result[3] = 0.25f * s;
			result[0] = (m21 - m12) / s;
			result[1] = (m02 - m20) / s;
			result[2] = (m10 - m01) / s;
		}
		else if (m00 > m11 && m00 > m22)
		{
			float s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;

			result[3] = (m21 - m12) / s;
			result[0] = 0.25f * s;
			result[1] = (m01 + m10) / s;
			result[2] = (m02 + m20) / s;
		}
		else if (m11 > m22)
		{
			float s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;

			result[3] = (m02 - m20) / s;
			result[0] = (m01 + m10) / s;
			result[1] = 0.25f * s;
			result[2] = (m12 + m21) / s;
		}
		else
		{
			float s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;

			result[3] = (m10 - m01) / s;
			result[0] = (m02 + m20) / s;
			result[1] = (m12 + m21) / s;
			result[2] = 0.25f * s;
		}

		QuatNormalize(result);
	}

	void QuatFromTo(const float* a, const float* b, float* result)
	{
		float from[3] = { a[0], a[1], a[2] };
		float to[3] = { b[0], b[1], b[2] };

		result[0] = 0.0f;
		result[1] = 0.0f;
		result[2] = 0.0f;
		result[3] = 1.0f;

		if (!Normalize(from) || !Normalize(to))
		{
			return;
		}

		float axis[3];
		Cross(from, to, axis);

		float cosine = Dot(from, to);

		if (Length(axis) < 1e-6f)
		{
			return;
		}

		result[0] = axis[0];
		result[1] = axis[1];
		result[2] = axis[2];
		result[3] = 1.0f + cosine;

		QuatNormalize(result);
	}

	void MatrixTransformVector(const float* matrix, const float* vector, float* result)
	{
		for (int i = 0; i < 3; i++)
		{
			result[i] = vector[0] * matrix[i] + vector[1] * matrix[4 + i] + vector[2] * matrix[8 + i];
		}
	}

	void MatrixAffineInverse(const float* matrix, float* result)
	{
		float a = matrix[0];
		float b = matrix[1];
		float c = matrix[2];
		float d = matrix[4];
		float e = matrix[5];
		float f = matrix[6];
		float g = matrix[8];
		float h = matrix[9];
		float i = matrix[10];

		float determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
		float inverse = fabsf(determinant) > 1e-12f ? 1.0f / determinant : 0.0f;

		result[0] = (e * i - f * h) * inverse;
		result[1] = (c * h - b * i) * inverse;
		result[2] = (b * f - c * e) * inverse;
		result[3] = 0.0f;
		result[4] = (f * g - d * i) * inverse;
		result[5] = (a * i - c * g) * inverse;
		result[6] = (c * d - a * f) * inverse;
		result[7] = 0.0f;
		result[8] = (d * h - e * g) * inverse;
		result[9] = (b * g - a * h) * inverse;
		result[10] = (a * e - b * d) * inverse;
		result[11] = 0.0f;

		float translation[3];
		MatrixTransformVector(result, matrix + 12, translation);

		result[12] = -translation[0];
		result[13] = -translation[1];
		result[14] = -translation[2];
		result[15] = 1.0f;
	}

	// G4::QuaternionSIMDf::ToAngles / FromAngles
	void QuatToAngles(const float* q, float& first, float& second, float& third)
	{
		float x = q[0];
		float y = q[1];
		float z = q[2];
		float w = q[3];
		float numerator = 2.0f * x * z + 2.0f * y * w;
		float denominator = 1.0f - 2.0f * (x * x + y * y);
		float length = sqrtf(numerator * numerator + denominator * denominator);

		second = atan2f(2.0f * (x * w - z * y), length);

		if (length <= 0.00001f)
		{
			first = 0.0f;
			third = atan2f(2.0f * (w * z - y * x), 1.0f - 2.0f * (z * z + y * y));
		}
		else
		{
			first = atan2f(numerator, denominator);
			third = atan2f(2.0f * (w * z + y * x), 1.0f - 2.0f * (x * x + z * z));
		}
	}

	void QuatFromAngles(float first, float second, float third, float* q)
	{
		float sa = sinf(first * 0.5f);
		float ca = cosf(first * 0.5f);
		float sb = sinf(second * 0.5f);
		float cb = cosf(second * 0.5f);
		float sc = sinf(third * 0.5f);
		float cc = cosf(third * 0.5f);

		q[0] = cb * sa * sc + cc * sb * ca;
		q[1] = cb * sa * cc - sc * sb * ca;
		q[2] = cb * ca * sc - cc * sb * sa;
		q[3] = cb * ca * cc + sc * sb * sa;
	}
}