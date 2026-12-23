"""PlatformIO pre-build step: upstream/src + patches + src -> .generated/src.

The upstream checkout stays untouched, so updating it is a submodule bump.
"""

import os
import shutil
import subprocess
from pathlib import Path

Import("env")  # noqa: F821  (injected by PlatformIO)

project = Path(env.subst("$PROJECT_DIR"))  # noqa: F821
upstream = project / "upstream" / "src"
generated = project / ".generated"

if not (upstream / "main.cpp").is_file():
    raise SystemExit("inkdeck/upstream is empty. Run from the repository root: git submodule update --init inkdeck/upstream")

shutil.rmtree(generated, ignore_errors=True)
shutil.copytree(upstream, generated / "src")

# Hide the surrounding repository: inside one, git apply skips paths it does not
# know and still reports success.
git_env = {**os.environ, "GIT_CEILING_DIRECTORIES": str(project)}
for name in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"):
    git_env.pop(name, None)
for patch in sorted((project / "patches").glob("*.patch")):
    subprocess.run(["git", "apply", str(patch)], cwd=generated, env=git_env, check=True)

shutil.copytree(project / "src", generated / "src", dirs_exist_ok=True)
