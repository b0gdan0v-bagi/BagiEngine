"""
The providers a preset can name (tools/artgen/CLAUDE.md, "Presets"): the spec of each (artgen_generators.ProviderSpec), found without
an instance or a network, and the generators of one run of the service (`Providers`).
"""

import artgen_comfyui
import artgen_gemini
import artgen_preset
import comfyui_check
from artgen_generators import FakeGenerator

SPECS = {spec.name: spec for spec in (artgen_comfyui.SPEC, artgen_gemini.SPEC)}


def spec_of(name, label):
    """The spec of a provider; `label` names who asks in the refusal."""
    spec = SPECS.get(name)
    if spec is None:
        raise artgen_preset.PresetError(f"{label}: no provider '{name}' (known: {', '.join(SPECS)})")
    return spec


class Providers:
    """The generators one run of the service has. The default one is the first: ComfyUI among the real ones."""

    def __init__(self, generators):
        self._generators = list(generators)

    @property
    def default(self):
        return self._generators[0]

    def get(self, name):
        """The generator that runs the presets of the provider `name`; None when there is none."""
        return next((generator for generator in self._generators if generator.serves(name)), None)

    def all(self):
        """(spec, generator) of every known provider that has a generator."""
        pairs = ((spec, self.get(name)) for name, spec in SPECS.items())
        return [(spec, generator) for spec, generator in pairs if generator is not None]


def make_providers(kind="comfyui", url=None):
    """`comfyui` means the real providers (`url` is ComfyUI's), `fake` one fake that stands for every provider."""
    if kind == "fake":
        return Providers([FakeGenerator()])
    if kind == "comfyui":
        comfyui = artgen_comfyui.ComfyUIGenerator(comfyui_check.resolve_url(url), artgen_comfyui.default_install_root())
        return Providers([comfyui, artgen_gemini.GeminiGenerator()])
    raise ValueError(f"unknown generator '{kind}' (comfyui, fake)")
