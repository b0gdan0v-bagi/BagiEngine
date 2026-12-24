"""
What a collision part of a model is (CLAUDE.md of this folder), for every script of model3d/ that draws, counts, weighs or places
meshes. It imports nothing of Blender.
"""

# The engine's kCollisionNodePrefix
PART_PREFIX = "UCX_"


def is_part(obj):
    """Whether the Blender object is a collision part: it is never drawn, counted, bound or placed by itself."""
    return obj.type == "MESH" and obj.name.startswith(PART_PREFIX)
