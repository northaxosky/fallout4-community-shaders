#ifndef FO4_SHADER_FIXES_FLAGS_H
#define FO4_SHADER_FIXES_FLAGS_H

#ifdef __cplusplus
#	include <cstdint>
#endif

namespace ShaderFixesFlags
{
#ifdef __cplusplus
	inline constexpr std::uint32_t
#else
	static const uint
#endif
		EncodedHairDirection = 1u << 0;
}
#endif
