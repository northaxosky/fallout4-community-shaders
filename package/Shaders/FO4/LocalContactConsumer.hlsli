#ifndef FO4_LOCAL_CONTACT_CONSUMER_HLSLI
#define FO4_LOCAL_CONTACT_CONSUMER_HLSLI

// Lighting call sites stay declarative and compile away without the feature.
#include "FO4/LightPassTerms.hlsli"

#ifdef FO4_LOCAL_CONTACT
#	include "FO4/ForwardPosition.hlsli"
#	include "FO4/GBufferViews.hlsli"
#	include "FO4/LightLimitFixConsumer.hlsli"
#	include "ScreenSpaceShadows/ScreenSpaceShadows.hlsli"

namespace FO4LocalContact
{
	struct Receiver
	{
		bool active;
		float visibility;
		float3 faceNormal;
	};

	float3 PixelPosition(int2 pixel)
	{
		const float2 uv = FO4Forward::ScreenUV(float3(float2(pixel) + 0.5, 0.0));
		return FO4Forward::Unproject(uv, SharedData::DepthTexture.Load(int3(pixel, 0)).x);
	}

	// The neighbor closer in depth lies on the same surface.
	float3 Tangent(int2 pixel, int2 axis, float3 position)
	{
		const float3 next = PixelPosition(pixel + axis) - position;
		const float3 previous = position - PixelPosition(pixel - axis);
		return abs(next.z) < abs(previous.z) ? next : previous;
	}

	// FO4: deferred lights have no mesh derivatives; depth gives the face.
	float3 FaceNormal(int2 pixel)
	{
		const float3 position = PixelPosition(pixel);
		const float3 normal = normalize(cross(Tangent(pixel, int2(1, 0), position), Tangent(pixel, int2(0, 1), position)));
		return dot(normal, position) > 0.0 ? -normal : normal;
	}

	bool IsFlagged(uint lightFlags)
	{
		return (lightFlags & LightLimitFix::LightFlags::ContactShadow) != 0;
	}

	Receiver Decode(uint lightFlags, float2 pixelPosition, float rawDepth, float viewZ, float materialClass)
	{
		Receiver receiver = { false, 1.0, 0.0.xxx };
		uint width, height;
		ScreenSpaceShadows::LocalContactShadowTexture.GetDimensions(width, height);
		// FO4: first person casts but never receives; class 1 is alpha-tested hair.
		receiver.active = width > 0 && FO4SharedData::EnabledLightLimitFix != 0 && IsFlagged(lightFlags) &&
		                  !FO4Depth::IsFirstPerson(rawDepth) && !FO4GBufferViews::IsHair(materialClass);
		[branch] if (receiver.active)
		{
			const int2 pixel = int2(pixelPosition);
			receiver.visibility = ScreenSpaceShadows::GetLocalContactShadow(float2(pixel) + 0.5, viewZ);
			receiver.faceNormal = FaceNormal(pixel);
		}
		return receiver;
	}

	float Visibility(Receiver receiver, uint lightFlags)
	{
		return receiver.active && IsFlagged(lightFlags) ? receiver.visibility : 1.0;
	}

	float FaceShadow(Receiver receiver, uint lightFlags, float3 lightDirection)
	{
		float shadow = 1.0;
		[branch] if (receiver.active && IsFlagged(lightFlags))
			shadow = ScreenSpaceShadows::GetLocalContactFaceShadow(receiver.faceNormal, lightDirection);
		return shadow;
	}
}

#	define FO4_LOCAL_CONTACT_ANY_LIGHT LightLimitFix::LightFlags::ContactShadow
#	define FO4_LOCAL_CONTACT_NO_CLASS 0.0
#	define FO4_LOCAL_CONTACT_DECODE(contact, lightFlags, pixelPosition, rawDepth, viewZ, materialClass) \
		const FO4LocalContact::Receiver contact = FO4LocalContact::Decode(lightFlags, pixelPosition, rawDepth, viewZ, materialClass)
// The traced visibility dims the whole light, transmission included.
#	define FO4_LOCAL_CONTACT_SHADOW(contact, lightFlags, attenuation) \
		attenuation *= FO4LocalContact::Visibility(contact, lightFlags)
// Declares what FO4_PASS_FACE_SHADOW reads; transmission is exempt from it.
#	define FO4_LOCAL_CONTACT_FACE(contact, lightFlags, lightDirection) \
		const float localContactFace = FO4LocalContact::FaceShadow(contact, lightFlags, lightDirection)
#	define FO4_LOCAL_CONTACT_FACE_SCALE(term) \
		term *= localContactFace
#else
#	define FO4_LOCAL_CONTACT_DECODE(contact, lightFlags, pixelPosition, rawDepth, viewZ, materialClass)
#	define FO4_LOCAL_CONTACT_SHADOW(contact, lightFlags, attenuation)
#	define FO4_LOCAL_CONTACT_FACE(contact, lightFlags, lightDirection)
#	define FO4_LOCAL_CONTACT_FACE_SCALE(term)
#endif
#endif
