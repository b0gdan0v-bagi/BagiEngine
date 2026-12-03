"""What the Docker context of the room server leaves out (tools/rooms/Dockerfile.dockerignore). Run: python3 -m unittest discover tools/rooms/tests"""

import unittest
from pathlib import Path

IGNORE_FILE = Path(__file__).resolve().parents[1] / "Dockerfile.dockerignore"

# `**/` also matches the root, so one pattern covers the engine's own checkout and a game root with engine/ in it
SECRET_PATTERNS = ("**/.env", "**/.env.*", "**/*.jks", "**/*.keystore", "**/*.p12", "**/*.pem", "**/*.key")


def read_patterns() -> list[str]:
    lines = (line.strip() for line in IGNORE_FILE.read_text(encoding="utf-8").splitlines())
    return [line for line in lines if line and not line.startswith("#")]


class DockerignoreTest(unittest.TestCase):
    def test_secrets_stay_out_of_the_context_at_every_depth(self):
        patterns = read_patterns()
        for secret in SECRET_PATTERNS:
            self.assertIn(secret, patterns)

    def test_nothing_is_taken_back(self):
        # The last match wins in Docker, so a `!` line could bring a secret back
        self.assertEqual([], [pattern for pattern in read_patterns() if pattern.startswith("!")])


if __name__ == "__main__":
    unittest.main()
