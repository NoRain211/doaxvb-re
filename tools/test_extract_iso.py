# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic listing checks; optionally exercise a real extract-xiso binary."""
import os
import io
import json
import shutil
import sys
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from extract_iso import extract, listing_files, run_logged, sha256
from run_game import build_inputs, launch, saved_launcher_settings


def listing(entries, count=1):
    return "extract-xiso test\nlisting synthetic.iso:\n" + entries + f"\n{count} files in synthetic.iso total 3 bytes\n"


class ExtractionTests(unittest.TestCase):
    def setUp(self):
        # The launcher's Vulkan choice exports RECOMP_RENDERER=vulkan; a shell
        # that inherited it must not change which runner build_inputs() picks.
        self.enterContext(patch.dict(os.environ))
        os.environ.pop("RECOMP_RENDERER", None)

    def test_live_log_and_failed_command(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            log, gate = root / "build.log", root / "continue"

            class Console(io.StringIO):
                def write(console, text):
                    if text.strip() == "ready":
                        self.assertIn(b"ready", log.read_bytes())
                        gate.touch()
                    return super().write(text)

            script = ("import pathlib,sys,time; print('ready',flush=True); "
                      "p=pathlib.Path(sys.argv[1]); deadline=time.monotonic()+5\n"
                      "while not p.exists() and time.monotonic()<deadline: time.sleep(.01)\n"
                      "print('compiler error' if p.exists() else 'output was buffered',file=sys.stderr); "
                      "sys.exit(7)")
            console = Console()
            with patch("sys.stdout", console), self.assertRaises(subprocess.CalledProcessError) as failure:
                run_logged([sys.executable, "-u", "-c", script, str(gate)], log)
            self.assertEqual(failure.exception.returncode, 7)
            self.assertTrue(str(failure.exception).endswith(f"compiler error (log: {log})"))
            self.assertTrue(gate.exists(), "Output must reach the console before the child exits")
            self.assertIn("compiler error", console.getvalue())
            self.assertIn(b"compiler error", log.read_bytes())

    def test_relative_receipt_survives_moving_the_game_folder(self):
        with tempfile.TemporaryDirectory() as folder:
            first = Path(folder).resolve() / "first"
            work = first / "private/setup-synthetic"
            disc = work / "disc"
            disc.mkdir(parents=True)
            (disc / "synthetic.xbe").write_bytes(b"synthetic game input")
            (work / "runner").write_bytes(b"synthetic runner")
            (work / "build-receipt.json").write_text(json.dumps({
                "status": "built-unverified", "disc": "private/setup-synthetic/disc",
                "runner": "private/setup-synthetic/runner", "runner_sha256": sha256(work / "runner"),
                "xbe_sha256": sha256(disc / "synthetic.xbe")}))
            (first / "private/active-build.json").write_text(
                json.dumps({"receipt": "private/setup-synthetic/build-receipt.json"}))
            moved = first.rename(Path(folder).resolve() / "moved")
            work = moved / "private/setup-synthetic"
            self.assertEqual(build_inputs(moved),
                             (work / "runner", work / "disc/synthetic.xbe", work / "build-receipt.json"))

    def test_fog_setting_defaults_on(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "private").mkdir()
            for saved, expected in (({}, "1"), ({"fog": True}, "1"), ({"fog": False}, "0")):
                (root / "private/launcher.json").write_text(json.dumps(saved))
                self.assertEqual(saved_launcher_settings(root)["RECOMP_D3D_FOG"], expected)

    def test_built_runner_receipt_selection_and_identity(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            work = root / "private/setup-synthetic"
            disc = work / "disc"
            disc.mkdir(parents=True)
            image = disc / "synthetic.xbe"
            image.write_bytes(b"synthetic game input")
            runner = work / "runner.exe"
            runner.write_bytes(b"synthetic runner")
            receipt = work / "build-receipt.json"
            data = {"status": "built-unverified", "disc": str(disc), "runner": str(runner),
                    "runner_sha256": sha256(runner), "xbe_sha256": sha256(image),
                    "recipe_sha256": "synthetic-recipe", "generation_parity": "exact-local-match"}
            receipt.write_text(json.dumps(data))
            with patch("run_game.subprocess.run") as run, patch.dict(os.environ):
                os.environ.pop("RECOMP_AUDIO_GAIN", None)
                run.return_value.returncode = 0
                self.assertEqual(launch(root), 0)
                self.assertEqual(run.call_args.args[0], [str(runner), "--xbe", str(image), "--vsync"])
                self.assertEqual(run.call_args.kwargs["env"]["RECOMP_AUDIO_GAIN"], "1")
                self.assertEqual(run.call_args.kwargs["env"]["RECOMP_USER_MUSIC"],
                                 str(root / "private" / "UserMusic"))
                self.assertEqual(run.call_args.kwargs["env"]["RECOMP_KEYBOARD_SETTINGS"],
                                 str(root / "private" / "keyboard.json"))
                log = next((root / "private").glob("run-*.log")).read_text()
                self.assertIn(data["runner_sha256"], log)
                self.assertIn(str(receipt), log)
                self.assertIn("recipe_sha256: synthetic-recipe", log)
                self.assertIn("generation_parity: exact-local-match", log)
            second = root / "private/setup-second"
            second.mkdir()
            (second / "build-receipt.json").write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError, "Multiple builds"):
                build_inputs(root)
            selected = root / "private/active-build.json"
            selected.write_text(json.dumps({"receipt": str(receipt.relative_to(root))}))
            self.assertEqual(build_inputs(root), (runner, image, receipt))
            self.assertEqual(build_inputs(root, receipt), (runner, image, receipt))
            with patch.dict(os.environ, RECOMP_RENDERER="vulkan"), patch("run_game.sys.platform", "win32"):
                with self.assertRaisesRegex(ValueError, "no Vulkan renderer"):
                    build_inputs(root, receipt)
                vulkan = work / "runner_vulkan.exe"
                vulkan.write_bytes(b"synthetic Vulkan runner")
                receipt.write_text(json.dumps(dict(data, vulkan_runner=str(vulkan),
                                                   vulkan_runner_sha256=sha256(vulkan))))
                self.assertEqual(build_inputs(root, receipt), (vulkan, image, receipt))
                vulkan.write_bytes(b"changed Vulkan runner")
                with self.assertRaisesRegex(ValueError, "differs from the build receipt"):
                    build_inputs(root, receipt)
            with patch.dict(os.environ, RECOMP_RENDERER="vulkan"), patch("run_game.sys.platform", "linux"):
                self.assertEqual(build_inputs(root, receipt), (runner, image, receipt))
            receipt.write_text(json.dumps(data))
            runner.write_bytes(b"changed binary")
            with self.assertRaisesRegex(ValueError, "differs from the build receipt"):
                build_inputs(root, receipt)
            runner.write_bytes(b"synthetic runner")
            image.write_bytes(b"changed game")
            with self.assertRaisesRegex(ValueError, "differs from the build receipt"):
                build_inputs(root, receipt)
            data["status"] = "failed"
            receipt.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError, "Build is incomplete"):
                build_inputs(root, receipt)
            outside = root / "outside.json"
            outside.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError, "inside this checkout"):
                build_inputs(root, outside)

    def test_saved_title_idle_setting(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "private").mkdir()
            for saved, expected in (({}, "default"), ({"title_idle": "no-cutscene"}, "no-cutscene"),
                                    ({"title_idle": "cpu-exhibition"}, "cpu-exhibition"),
                                    ({"title_idle": "other"}, "default"), ({"title_idle": 3}, "default")):
                (root / "private/launcher.json").write_text(json.dumps(saved))
                self.assertEqual(saved_launcher_settings(root)["RECOMP_TITLE_IDLE"], expected)

    def test_saved_demo_cut_hold_setting(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "private").mkdir()
            for saved, expected in (({}, None), ({"demo_cut_hold": False}, None),
                                    ({"demo_cut_hold": True}, "12"), ({"demo_cut_hold": "yes"}, None)):
                (root / "private/launcher.json").write_text(json.dumps(saved))
                self.assertEqual(saved_launcher_settings(root).get("RECOMP_DEMO_CUT_HOLD"), expected)

    def test_saved_free_camera_setting(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "private").mkdir()
            for saved, expected in (({}, None), ({"free_camera": False}, None),
                                    ({"free_camera": True}, "1"), ({"free_camera": "yes"}, None)):
                (root / "private/launcher.json").write_text(json.dumps(saved))
                self.assertEqual(saved_launcher_settings(root).get("RECOMP_FREE_CAMERA"), expected)

    def test_saved_keyboard_port_and_cli_override(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "private").mkdir()
            for saved, expected in (({}, "0"), ({"keyboardPort": 0}, "0"), ({"keyboardPort": 2}, "2"),
                                    ({"keyboardPort": 3}, "3"), ({"keyboardPort": 4}, "0"),
                                    ({"keyboardPort": -1}, "0"), ({"keyboardPort": True}, "0"),
                                    ({"keyboardPort": "1"}, "0")):
                (root / "private/launcher.json").write_text(json.dumps(saved))
                self.assertEqual(saved_launcher_settings(root).get("RECOMP_KEYBOARD_PORT"), expected)
            (root / "recomp_program_runner.exe").touch()
            imported = root / "private/imported-disc"
            disc = imported / "disc"
            disc.mkdir(parents=True)
            (imported / "receipt.json").write_text(json.dumps({"status": "extracted"}))
            (disc / "synthetic.xbe").touch()
            with patch("run_game.subprocess.run") as run:
                run.return_value.returncode = 0
                self.assertEqual(launch(root, keyboard_port=2), 0)
                self.assertEqual(run.call_args.args[0],
                                 [str(root / "recomp_program_runner.exe"), "--xbe",
                                  str(disc / "synthetic.xbe"), "--vsync", "--keyboard-port", "2"])
                self.assertEqual(run.call_args.kwargs["env"]["RECOMP_KEYBOARD_PORT"], "2")
                self.assertEqual(run.call_args.kwargs["env"]["RECOMP_KEYBOARD_SETTINGS"],
                                 str(root / "private" / "keyboard.json"))
            with self.assertRaisesRegex(ValueError, "Keyboard port must be 0..3"):
                launch(root, keyboard_port=4)

    def test_launch_prerequisites_and_command(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            with self.assertRaisesRegex(ValueError, "No playable runner"):
                launch(root)
            (root / "recomp_program_runner.exe").touch()
            imported = root / "private/imported-disc"
            disc = imported / "disc"
            disc.mkdir(parents=True)
            with self.assertRaises(OSError):
                launch(root)
            (imported / "receipt.json").write_text(json.dumps({"status": "extracted"}))
            (disc / "synthetic.xbe").touch()
            with patch("run_game.subprocess.run") as run, \
                    patch.dict(os.environ, {"RECOMP_AUDIO_GAIN": "0.5"}):
                run.return_value.returncode = 7
                self.assertEqual(launch(root), 7)
                self.assertEqual(run.call_args.args[0],
                                 [str(root / "recomp_program_runner.exe"), "--xbe",
                                  str(disc / "synthetic.xbe"), "--vsync"])
                self.assertEqual(run.call_args.kwargs["env"]["RECOMP_AUDIO_GAIN"], "0.5")
                self.assertEqual(run.call_args.kwargs["cwd"], disc)
            # Without a build receipt there is no Vulkan runner to start.
            with patch.dict(os.environ, RECOMP_RENDERER="vulkan"), patch("run_game.sys.platform", "win32"):
                with self.assertRaisesRegex(ValueError, "Vulkan renderer needs a build"):
                    launch(root)

    def test_paths_and_complete_listing(self):
        self.assertEqual(listing_files(listing("/sub/ (0 bytes)\n/sub/a.txt (3 bytes)")),
                         {"sub/a.txt": 3})
        for name in ("../escape", "a/../escape", "/absolute", "C:/escape", "NUL", "a:stream", "a.", "a\nname"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                listing_files(listing(f"/{name} (3 bytes)"))
        for entries, count in (("/a (3 bytes)\n/A (3 bytes)", 2),
                               ("/a (3 bytes)\n/a/b (3 bytes)", 2),
                               ("/a (3 bytes)", 2), ("/a (3 bytes)\nWARNING: truncated", 1)):
            with self.assertRaises(ValueError):
                listing_files(listing(entries, count))

    @unittest.skipUnless(os.environ.get("EXTRACT_XISO_TEST_TOOL"), "optional real extractor check")
    def test_real_extraction_and_no_overwrite(self):
        private = Path(__file__).resolve().parents[1] / "private"
        with tempfile.TemporaryDirectory(prefix="extract-test-", dir=private) as folder:
            root = Path(folder).resolve()
            self.assertTrue(root.is_relative_to(private.resolve()))
            source = root / "synthetic input"
            source.mkdir()
            (source / "sub").mkdir()
            (source / "sub" / "payload.txt").write_bytes(b"synthetic payload\n")
            iso = root / "synthetic.iso"
            tool = os.environ["EXTRACT_XISO_TEST_TOOL"]
            subprocess.run([tool, "-m", "-c", str(source), str(iso)], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            before = sha256(iso)
            output = root / "result"
            disc = extract(iso, output, tool)
            self.assertEqual((disc / "sub/payload.txt").read_bytes(), b"synthetic payload\n")
            # Exercise the same defaults as a dropped ISO, including spaces in paths.
            package = root / "drop package"
            artifacts = package / "tools/artifacts"
            artifacts.mkdir(parents=True)
            shutil.copy2(tool, artifacts / "extract-xiso.exe")
            script = package / "tools/extract_iso.py"
            shutil.copy2(Path(__file__).with_name("extract_iso.py"), script)
            subprocess.run([sys.executable, str(script), str(iso)], check=True,
                           cwd=root, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            self.assertEqual((package / "private/imported-disc/disc/sub/payload.txt").read_bytes(),
                             b"synthetic payload\n")
            self.assertEqual(before, sha256(iso))
            self.assertTrue((output / "receipt.json").exists())
            with self.assertRaises(FileExistsError):
                extract(iso, output, tool)
            self.assertEqual((disc / "sub/payload.txt").read_bytes(), b"synthetic payload\n")


if __name__ == "__main__":
    unittest.main()
