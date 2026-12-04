# SPDX-License-Identifier: GPL-3.0-or-later
"""Launch an ISO build by receipt, or a separately installed runner."""
import argparse
from datetime import datetime
import json
import os
from pathlib import Path
import subprocess
import sys

from extract_iso import package_root, sha256


def build_inputs(root, receipt_path=None):
    private = (root / "private").resolve()
    selected = private / "active-build.json"
    if receipt_path is None and selected.is_file():
        receipt_path = root / json.loads(selected.read_text(encoding="utf-8"))["receipt"]
    if receipt_path is None:
        receipts = [path for path in private.glob("setup-*/build-receipt.json")
                    if json.loads(path.read_text(encoding="utf-8")).get("status") == "built-unverified"]
        if len(receipts) > 1:
            raise ValueError("Multiple builds found. Drop the intended build-receipt.json onto RunGame.cmd.")
        if not receipts:
            return None
        receipt_path = receipts[0]
    receipt_path = Path(receipt_path).resolve(strict=True)
    if not receipt_path.is_relative_to(private):
        raise ValueError("Build receipt must be inside this checkout's private folder.")
    receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
    if receipt.get("status") != "built-unverified":
        raise ValueError("Build is incomplete; see its build-receipt.json and logs.")
    # The Windows launcher's Renderer choice; elsewhere the only runner already draws with SDL GPU.
    key = "vulkan_runner" if vulkan_requested() else "runner"
    if key not in receipt:
        raise ValueError("This build has no Vulkan renderer. Build the game again, or choose Direct3D 11.")
    # Current receipts name paths relative to the game folder, so it can move; older ones are absolute.
    runner = (root / receipt[key]).resolve(strict=True)
    disc = (root / receipt["disc"]).resolve(strict=True)
    if not runner.is_relative_to(private) or not disc.is_relative_to(private):
        raise ValueError("Build paths must remain inside this checkout's private folder.")
    images = list(disc.glob("*.xbe"))
    if len(images) != 1:
        raise ValueError("Expected exactly one root XBE in the built disc.")
    if sha256(runner) != receipt[key + "_sha256"] or sha256(images[0]) != receipt["xbe_sha256"]:
        raise ValueError("Runner or game executable differs from the build receipt; rebuild before launching.")
    return runner, images[0], receipt_path


def vulkan_requested():
    return sys.platform == "win32" and os.environ.get("RECOMP_RENDERER") == "vulkan"


def launch(root, receipt_path=None, keyboard_port=None):
    built = build_inputs(root, receipt_path)
    if built is not None:
        runner, image, receipt_path = built
        print(f"Using build receipt: {receipt_path}", flush=True)
        return run(runner, image, root, receipt_path, keyboard_port=keyboard_port)
    if vulkan_requested():
        raise ValueError("The Vulkan renderer needs a build from BuildGame.cmd. Build the game, or choose Direct3D 11.")
    candidates = [root / "recomp_program_runner.exe",
                  root / "recomp_program_runner",
                  root / "build/recomp-program/Release/recomp_program_runner.exe",
                  root / "build/recomp-program/recomp_program_runner"]
    runner = next((path for path in candidates if path.is_file()), None)
    if runner is None:
        raise ValueError("No playable runner found. Drop your ISO onto BuildGame.cmd first; "
                         "see docs/building.md for required build tools.")
    imported = root / "private/imported-disc"
    receipt = json.loads((imported / "receipt.json").read_text(encoding="utf-8"))
    if receipt.get("status") != "extracted":
        raise ValueError("Extraction is incomplete. Drop your ISO onto ExtractIso.cmd first.")
    images = list((imported / "disc").glob("*.xbe"))
    if len(images) != 1:
        raise ValueError("Expected exactly one root XBE in the extracted disc; cannot choose safely.")
    release_path = root / "release.json"
    if release_path.is_file():
        release = json.loads(release_path.read_text(encoding="utf-8"))
        if sha256(runner) != release["runner_sha256"] or sha256(images[0]) != release["xbe_sha256"]:
            raise ValueError("Runner or game executable does not match this release.")
    return run(runner, images[0], root, release_path if release_path.is_file() else None,
               keyboard_port=keyboard_port)


# What the game does when its title screen is left idle; see docs/title-idle.md.
TITLE_IDLE = ("default", "no-cutscene", "cpu-exhibition")
# Frames a demo scene cut holds when the launcher's "Shorter demo cuts" is on.
DEMO_CUT_HOLD_SHORT = "12"


def saved_launcher_settings(root):
    path = root / "private" / "launcher.json"
    try:
        settings = json.loads(path.read_text(encoding="utf-8"))
        idle = settings.get("title_idle")
        kb_port = settings.get("keyboardPort")
        valid_kb_port = isinstance(kb_port, int) and not isinstance(kb_port, bool) and 0 <= kb_port <= 3
        return {"RECOMP_D3D_SCALE": f"{int(settings.get('height', 480)) / 480:.4f}",
                "RECOMP_D3D_MSAA": str(int(settings.get("msaa", 1))),
                "RECOMP_D3D_SMAA": "1" if settings.get("smaa") else "0",
                # On by default, as in the Windows launcher; the SDL GPU presenter draws it too.
                "RECOMP_D3D_FOG": "0" if settings.get("fog") is False else "1",
                "RECOMP_AUDIO_GAIN": f"{int(settings.get('volume', 100)) / 100:.4f}",
                "RECOMP_MUSIC_SHUFFLE": "1" if settings.get("shuffle") else "0",
                "RECOMP_UNLOCK_SWIMSUITS": "1" if settings.get("unlock_swimsuits") else "0",
                "RECOMP_TITLE_IDLE": idle if idle in TITLE_IDLE else "default",
                "RECOMP_KEYBOARD_PORT": str(kb_port) if valid_kb_port else "0",
                **({"RECOMP_DEMO_CUT_HOLD": DEMO_CUT_HOLD_SHORT}
                   if settings.get("demo_cut_hold") is True else {}),
                **({"RECOMP_FREE_CAMERA": "1"}
                   if settings.get("free_camera") is True else {})}
    except (OSError, ValueError, TypeError, AttributeError, OverflowError):
        return {}


def run(runner, image, root, receipt_path=None, keyboard_port=None):
    if keyboard_port is not None and (isinstance(keyboard_port, bool) or not isinstance(keyboard_port, int)
                                      or not 0 <= keyboard_port <= 3):
        raise ValueError("Keyboard port must be 0..3 (P1..P4).")
    log_path = root / "private" / ("run-" + datetime.now().strftime("%Y%m%d-%H%M%S-%f") + ".log")
    env = dict(os.environ, RECOMP_USER_MUSIC=str(root / "private" / "UserMusic"))
    env.setdefault("RECOMP_KEYBOARD_SETTINGS", str(root / "private" / "keyboard.json"))
    if os.name != "nt":
        # Launcher.cmd passes its choices in the environment; run_game.sh
        # applies the choices launcher.sh saved.
        for name, value in saved_launcher_settings(root).items():
            env.setdefault(name, value)
    if keyboard_port is not None:
        env["RECOMP_KEYBOARD_PORT"] = str(keyboard_port)
    env.setdefault("RECOMP_AUDIO_GAIN", "1")  # the launcher's Volume choice overrides this
    env.setdefault("RECOMP_PERF_COUNTER", "1")
    command = [str(runner), "--xbe", str(image), "--vsync"]
    if keyboard_port is not None:
        command.extend(["--keyboard-port", str(keyboard_port)])
    print(f"Starting runner. Log: {log_path}", flush=True)
    with log_path.open("x", encoding="utf-8") as log:
        log.write(f"Build receipt: {receipt_path or 'legacy runner; no build receipt selected'}\n"
                  f"Runner SHA-256: {sha256(runner)}\nGame executable SHA-256: {sha256(image)}\n")
        if receipt_path:
            receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
            for key in ("recipe_sha256", "lifter_revision", "lifter_patch_sha256",
                        "program_manifest_sha256", "generation_parity"):
                if key in receipt:
                    log.write(f"{key}: {receipt[key]}\n")
        log.flush()
        result = subprocess.run(command, cwd=image.parent, env=env, stdout=log,
                                stderr=subprocess.STDOUT)
    print(f"Runner exited with code {result.returncode}. See {log_path}")
    return result.returncode


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("receipt", nargs="?", type=Path, help="Select a private build-receipt.json")
    parser.add_argument("--keyboard-port", type=int, choices=(0, 1, 2, 3), default=None,
                        help="Player port (0=P1..3=P4) driven by the keyboard")
    args = parser.parse_args()
    try:
        sys.exit(launch(package_root(), args.receipt, args.keyboard_port))
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"Cannot launch: {error}", file=sys.stderr)
        sys.exit(1)
