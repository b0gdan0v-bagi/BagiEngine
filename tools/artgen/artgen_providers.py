"""
The providers a preset can name (tools/artgen/CLAUDE.md, "Presets"): the spec of each (artgen_generators.ProviderSpec), found without
an instance or a network.
"""

import artgen_comfyui
import artgen_preset

SPECS = {spec.name: spec for spec in (artgen_comfyui.SPEC,)}


def spec_of(name, label):
    """The spec of a provider; `label` names who asks in the refusal."""
    spec = SPECS.get(name)
    if spec is None:
        raise artgen_preset.PresetError(f"{label}: no provider '{name}' (known: {', '.join(SPECS)})")
    return spec
