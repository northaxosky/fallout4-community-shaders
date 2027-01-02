#ifndef FO4_PREPASS_RECORD_ID_H
#define FO4_PREPASS_RECORD_ID_H

#ifdef __cplusplus
#	include <cstdint>
#endif

// Record ids by owner; TruePBR's marker ids follow the skin range.
namespace PrepassRecordId
{
#ifdef __cplusplus
	inline constexpr std::uint16_t
#else
	static const uint
#endif
		TruePBRFirst = 1,
		TruePBRLast = 24575,
		SkinFirst = 24576,
		SkinLast = 32764,
		// Past the target's 15 bits: TruePBR records that write no id there.
		TruePBROverflowFirst = 32768,
		TruePBROverflowLast = 65535;

#ifndef __cplusplus
	// The record target's alpha, a 16-bit unorm; the top bit is the owner's.
	float Pack(uint a_id)
	{
		return a_id / 65535.0;
	}

	uint Unpack(float a_unorm)
	{
		return uint(round(a_unorm * 65535.0)) & 0x7FFF;
	}

	bool IsSkin(uint a_id)
	{
		return a_id >= SkinFirst && a_id <= SkinLast;
	}
#endif
}
#endif
