#include "World/Forms/FormField.h"

#include "RE/B/BGSArtObject.h"
#include "RE/B/BGSReferenceEffect.h"
#include "RE/B/BGSShaderParticleGeometryData.h"
#include "RE/T/TESEffectShader.h"

#include <limits>

namespace cs::forms
{
	namespace
	{
		std::vector<FormField> WithParts(std::vector<FormField> a_fields)
		{
			for (auto& field : a_fields)
				field.refresh = Refresh::kParts;
			return a_fields;
		}

		std::vector<FormField> EffectRows()
		{
			using Effect = RE::BGSReferenceEffect;
			using Row = Rows<Effect>;
			const auto flag = [](std::string a_key, std::string a_label, Effect::Flag a_flag) {
				return Row::Toggle({ std::move(a_key), std::move(a_label) }, [](Effect& a_effect) -> auto& { return reinterpret_cast<std::uint32_t&>(a_effect.data.flags); }, std::to_underlying(a_flag));
			};
			return {
				Row::Link({ "art_object", "Art Object" }, [](Effect& a_effect) -> auto& { return a_effect.data.artObject; }),
				Row::Link({ "effect_shader", "Effect Shader" }, [](Effect& a_effect) -> auto& { return a_effect.data.effectShader; }),
				flag("face_target", "Face Target", Effect::Flag::kFaceTarget),
				flag("attach_to_camera", "Attach to Camera", Effect::Flag::kAttachToCamera),
				flag("inherit_rotation", "Inherit Rotation", Effect::Flag::kInheritRotation)
			};
		}

		std::vector<FormField> ParticleRows()
		{
			using Data = RE::BGSShaderParticleGeometryData;
			using Row = Rows<Data>;
			constexpr std::int64_t kMaxBox = std::numeric_limits<std::uint32_t>::max();
			return {
				// The game loads at least 1 and draws at most 40 passes.
				Row::Number({ "density", "Particle Density" }, [](Data& a_form) -> auto& { return a_form.data[Data::kParticleDensity].f; }, { 1.0f, 40.0f }, { 1.0f }),
				Row::Integer<std::uint32_t>({ "box_size", "Box Size", "The space around the camera that the particles fill." }, [](Data& a_form) -> auto& { return a_form.data[Data::kBoxSize].u; }, { 1, 10000 }, { 1, kMaxBox })
			};
		}
	}

	const FormType& VisualEffects()
	{
		static const FormType type{
			.section = "visual_effects",
			.name = "Visual Effect",
			.formType = RE::BGSReferenceEffect::FORM_ID,
			.fields = WithParts(EffectRows())
		};
		return type;
	}

	const FormType& Precipitation()
	{
		static const FormType type{
			.section = "precipitation",
			.name = "Precipitation",
			.formType = RE::BGSShaderParticleGeometryData::FORM_ID,
			.fields = WithParts(ParticleRows())
		};
		return type;
	}
}
