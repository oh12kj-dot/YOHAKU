"""Tests for tools/clean_yohaku.py. Everything runs in a temp fake root:
the real artifacts/, build/, local-models/ etc. are never touched."""

import contextlib
import hashlib
import io
import json
import os
import sys
import tempfile
import time
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import clean_yohaku

DAY = 86400


def write_file(path: Path, size: int, mtime: float | None = None) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"x" * size)
    if mtime is not None:
        os.utime(path, (mtime, mtime))
    return path


def args_for(root: Path, apply: bool = False, grace_hours: float = 0.0):
    return types.SimpleNamespace(root=str(root), apply=apply,
                                   grace_hours=grace_hours, out=None)


def run_capture(fn, args):
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        code = fn(args)
    return code, buf.getvalue()


class FakeRootTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.root = Path(self._tmp.name) / "repo"
        self.root.mkdir()
        self.now = time.time()

    def days_ago(self, days):
        return self.now - days * DAY


class CheckTests(FakeRootTest):
    def test_missing_areas_pass(self):  # fresh clone: nothing exists yet
        code, out = run_capture(clean_yohaku.cmd_check, args_for(self.root))
        self.assertEqual(code, 0, out)
        self.assertNotIn("[FAIL]", out)

    def test_over_artifacts_budget_fails(self):
        write_file(self.root / "artifacts" / "big.log", 200_000, self.days_ago(30))
        with mock.patch.object(clean_yohaku, "ARTIFACTS_BUDGET_BYTES", 100_000):
            code, out = run_capture(clean_yohaku.cmd_check, args_for(self.root))
        self.assertEqual(code, 1, out)
        self.assertIn("[FAIL] artifacts/", out)

    def test_local_models_growth_warns_only(self):
        write_file(self.root / "local-models" / "weights.bin", 200_000)
        with mock.patch.object(clean_yohaku, "LOCAL_MODELS_WARN_BYTES", 100_000):
            code, out = run_capture(clean_yohaku.cmd_check, args_for(self.root))
        self.assertEqual(code, 0, out)  # never deleted, never FAIL
        self.assertIn("[WARN] local-models/", out)
        self.assertNotIn("[FAIL]", out)

    def test_managed_build_excludes_windows_pin(self):
        write_file(self.root / "build" / "windows" / "Yohaku.exe", 500_000)
        write_file(self.root / "build" / "stray" / "junk.bin", 100_000)
        self.assertEqual(clean_yohaku.build_windows_size(self.root), 500_000)
        self.assertEqual(clean_yohaku.managed_build_size(self.root)[0], 100_000)


class ClassifyTests(FakeRootTest):
    def test_pins_are_exact_names_not_substrings(self):
        # Whole-name pins (case-insensitive); lookalike names stay candidates.
        self.assertEqual(clean_yohaku.build_top_class(Path("windows")), "KEEP-PINNED")
        self.assertEqual(clean_yohaku.build_top_class(Path("Windows")), "KEEP-PINNED")
        self.assertEqual(clean_yohaku.build_top_class(Path("windows-old")), "CANDIDATE")
        self.assertEqual(clean_yohaku.build_top_class(Path("my-windows-backup")), "CANDIDATE")
        self.assertEqual(clean_yohaku.artifacts_top_class(Path("user-products")), "KEEP-PINNED")
        self.assertEqual(clean_yohaku.artifacts_top_class(Path("User-Products")), "KEEP-PINNED")
        self.assertEqual(clean_yohaku.artifacts_top_class(Path("user-products-old")), "CANDIDATE")

    def test_receipt_json_pinned_and_ps1_families_owned(self):
        receipt = write_file(self.root / "artifacts" / "arrange-release.json", 10)
        self.assertEqual(clean_yohaku.artifacts_top_class(receipt), "KEEP-PINNED")
        log = write_file(self.root / "artifacts" / "native-build.log", 10)
        self.assertEqual(clean_yohaku.artifacts_top_class(log), "CANDIDATE")
        self.assertEqual(
            clean_yohaku.build_top_class(Path("native-validation")), "PS1-OWNED")
        self.assertEqual(
            clean_yohaku.build_top_class(Path("arrange-pending")), "PS1-OWNED")
        self.assertEqual(
            clean_yohaku.build_top_class(Path("x_before_windows")), "PS1-OWNED")
        self.assertEqual(
            clean_yohaku.build_top_class(Path("native-promotion-tests")), "CANDIDATE")


class PlanPruneTests(FakeRootTest):
    def test_oldest_first_until_under_budget(self):
        write_file(self.root / "artifacts" / "old" / "f.bin", 60_000, self.days_ago(30))
        write_file(self.root / "artifacts" / "mid" / "f.bin", 60_000, self.days_ago(20))
        write_file(self.root / "artifacts" / "new" / "f.bin", 60_000, self.days_ago(10))
        with mock.patch.object(clean_yohaku, "ARTIFACTS_BUDGET_BYTES", 100_000), \
                mock.patch.object(clean_yohaku, "TINY_BYTES", 1024):
            selected, info = clean_yohaku.plan_prune(self.root, "artifacts", now=self.now)
        self.assertEqual([e["name"] for e in selected], ["old", "mid"])
        self.assertEqual(info["projected_bytes"], 60_000)

    def test_pins_and_ps1_owned_never_selected(self):
        old = self.days_ago(30)
        write_file(self.root / "artifacts" / "user-products" / "f.bin", 90_000, old)
        write_file(self.root / "artifacts" / "arrange-release.json", 90_000, old)
        write_file(self.root / "artifacts" / ("native-validation-" + "a" * 32) / "f.bin", 90_000, old)
        write_file(self.root / "artifacts" / "old-junk" / "f.bin", 90_000, old)
        with mock.patch.object(clean_yohaku, "ARTIFACTS_BUDGET_BYTES", 100_000), \
                mock.patch.object(clean_yohaku, "TINY_BYTES", 1024):
            selected, _info = clean_yohaku.plan_prune(self.root, "artifacts", now=self.now)
        self.assertEqual([e["name"] for e in selected], ["old-junk"])

    def test_grace_skips_recent(self):
        write_file(self.root / "artifacts" / "recent" / "f.bin", 90_000, self.now)
        with mock.patch.object(clean_yohaku, "ARTIFACTS_BUDGET_BYTES", 50_000), \
                mock.patch.object(clean_yohaku, "TINY_BYTES", 1024):
            selected, info = clean_yohaku.plan_prune(
                self.root, "artifacts", grace_hours=6.0, now=self.now)
        self.assertEqual(selected, [])
        self.assertEqual([e["name"] for e in info["grace_skipped"]], ["recent"])

    def test_tiny_entries_never_selected_by_default(self):
        write_file(self.root / "artifacts" / "small-old" / "f.bin", 500, self.days_ago(30))
        with mock.patch.object(clean_yohaku, "ARTIFACTS_BUDGET_BYTES", 100):
            selected, info = clean_yohaku.plan_prune(self.root, "artifacts", now=self.now)
        self.assertEqual(selected, [])
        self.assertEqual([e["name"] for e in info["tiny_skipped"]], ["small-old"])


class PruneApplyTests(FakeRootTest):
    def _setup_artifacts(self):
        old = self.days_ago(30)
        write_file(self.root / "artifacts" / "old-junk" / "payload.exe", 90_000, old)
        write_file(self.root / "artifacts" / "user-products" / "keep.bin", 90_000, old)
        write_file(self.root / "artifacts" / "arrange-release.json", 1234, old)

    def test_dry_run_deletes_nothing_and_writes_no_manifest(self):
        self._setup_artifacts()
        with mock.patch.object(clean_yohaku, "ARTIFACTS_BUDGET_BYTES", 100_000), \
                mock.patch.object(clean_yohaku, "TINY_BYTES", 1024):
            code, out = run_capture(
                clean_yohaku.cmd_prune_artifacts, args_for(self.root, apply=False))
        self.assertEqual(code, 0, out)
        self.assertTrue((self.root / "artifacts" / "old-junk").is_dir())
        self.assertFalse((self.root / "build" / "retention-manifests").exists())

    def test_apply_deletes_selected_keeps_pins_writes_manifest_first(self):
        self._setup_artifacts()
        exe_bytes = (self.root / "artifacts" / "old-junk" / "payload.exe").read_bytes()
        with mock.patch.object(clean_yohaku, "ARTIFACTS_BUDGET_BYTES", 100_000), \
                mock.patch.object(clean_yohaku, "TINY_BYTES", 1024):
            code, out = run_capture(
                clean_yohaku.cmd_prune_artifacts, args_for(self.root, apply=True))
        self.assertEqual(code, 0, out)
        self.assertFalse((self.root / "artifacts" / "old-junk").exists())
        self.assertTrue((self.root / "artifacts" / "user-products").is_dir())
        self.assertTrue((self.root / "artifacts" / "arrange-release.json").is_file())
        manifests = list((self.root / "build" / "retention-manifests").glob(
            "*-prune-artifacts/manifest.json"))
        self.assertEqual(len(manifests), 1, out)
        payload = json.loads(manifests[0].read_text(encoding="utf-8"))
        self.assertEqual(payload["command"], "prune-artifacts")
        self.assertEqual([e["path"] for e in payload["entries"]], ["artifacts/old-junk"])
        self.assertEqual(payload["entries"][0]["sha256"]["payload.exe"],
                         hashlib.sha256(exe_bytes).hexdigest())

    def test_strip_links_preserves_targets(self):
        sentinel = write_file(self.root / "outside-sentinel.txt", 10)
        cand = self.root / "artifacts" / "cand"
        cand.mkdir(parents=True)
        link = cand / "link.txt"
        try:
            link.symlink_to(sentinel)
        except OSError:
            # No symlink privilege: a directory junction needs none on Windows.
            import subprocess

            target_dir = self.root / "outside-sentinel-dir"
            write_file(target_dir / "inner.txt", 10)
            link = cand / "dirlink"
            result = subprocess.run(
                ["cmd", "/c", "mklink", "/J", str(link), str(target_dir)],
                capture_output=True, text=True)
            if result.returncode != 0 or not (link.is_symlink() or link.is_junction()):
                self.skipTest(f"cannot create symlink/junction here: {result.stderr.strip()}")
            self.assertTrue(clean_yohaku.is_link(link))
            self.assertEqual(clean_yohaku.strip_links(cand), 1)
            self.assertTrue((target_dir / "inner.txt").is_file())
            self.assertFalse(link.exists())
            return
        self.assertEqual(clean_yohaku.strip_links(cand), 1)
        self.assertTrue(sentinel.is_file())
        self.assertFalse(link.exists() or link.is_symlink())


if __name__ == "__main__":
    unittest.main()
