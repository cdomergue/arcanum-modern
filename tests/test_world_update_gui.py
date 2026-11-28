"""Exercise the Tk package workflow against a disposable installation."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

GUI = Path(__file__).resolve().parents[1] / "tools/world-updates/package_gui.py"
spec = importlib.util.spec_from_file_location("world_update_gui", GUI)
gui = importlib.util.module_from_spec(spec)
try:
    spec.loader.exec_module(gui)
except ImportError as exc:
    if exc.name not in ("tkinter", "_tkinter"):
        raise
    gui = None


@unittest.skipUnless(gui, "Tk is unavailable")
class PackageWorkflow(unittest.TestCase):
    def test_author_inspect_install_and_review(self):
        try:
            root = gui.tk.Tk()
        except gui.tk.TclError as exc:
            self.skipTest(str(exc))
        self.addCleanup(lambda: root.destroy() if not closed else None)
        closed = False
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            source, package, game = (folder / name for name in ("source", "compiled", "game"))
            (game / "modules").mkdir(parents=True)
            resource = source / "scr/example.scr"
            resource.parent.mkdir(parents=True)
            resource.write_bytes(b"fixture")
            source_file = source / "manifest.json"
            settings = folder / "settings.json"
            app = gui.PackageManager(root, settings)
            root.update()
            self.assertEqual(len(app.tabs.tabs()), 6)

            def finish(action):
                action()
                deadline = time.monotonic() + 10
                while app.busy and time.monotonic() < deadline:
                    root.update()
                    time.sleep(0.01)
                self.assertFalse(app.busy, "Worker timed out")

            for key, path in (("source", source), ("output", package), ("game", game)):
                app.paths[key].set(str(path))
            manifest = dict(gui.TEMPLATE, resources=[dict(path="scr/example.scr", sha256="0"*64)],
                            operations=[dict(kind="global", id="flag", revision=1, field="global_flag", index=21)])
            app.replace_editor(gui.pretty(manifest), None)
            finish(app.refresh_hashes)
            self.assertTrue(app.dirty)
            self.assertEqual(app.parse_editor()["resources"][0]["sha256"], hashlib.sha256(b"fixture").hexdigest())
            with patch.object(gui.filedialog, "asksaveasfilename", return_value=str(source_file)):
                finish(app.save_manifest)
            self.assertFalse(app.dirty)
            finish(app.validate)
            finish(app.compile)
            self.assertTrue(package.samefile(app.paths["package"].get()))
            finish(app.inspect)
            self.assertIn("Verified", app.metadata["text"])
            self.assertGreater(int(app.tables["Operations"].set("0", "Bytes")), 0)
            app.tables["Operations"].focus("0")
            app.operation_details(SimpleNamespace(type=gui.tk.EventType.KeyPress))
            dialog = root.grab_current()
            self.assertEqual(dialog.title(), "Operation · flag")
            dialog.destroy()
            self.assertEqual(app.tables["Resources"].set("0", "Verification"), "Verified")

            install_root = game / "ArcanumModern/world-updates"
            finish(app.preflight)
            self.assertFalse(install_root.exists())
            self.assertIsNotNone(app.review)
            self.assertTrue(app.install_button.instate(["disabled"]))
            app.approval.invoke()
            self.assertTrue(app.install_button.instate(["!disabled"]))
            app.paths["package"].set(str(package))  # Changing input revokes consent.
            self.assertTrue(app.install_button.instate(["disabled"]))
            finish(app.preflight)
            app.approval.invoke()
            finish(app.install)
            self.assertEqual(gui.backend.registry_read(install_root), {"my-update": "my-update/1"})
            finish(lambda: app.registry(True))
            report = app.registry_text.get("1.0", "end")
            self.assertIn("Composition verified", report)
            self.assertIn("installed my-update revision 1", report)

            (package / "scr/example.scr").write_bytes(b"changed")
            finish(app.inspect)
            self.assertEqual(app.tables["Resources"].set("0", "Verification"), "Checksum mismatch")
            finish(app.preflight)
            self.assertTrue(app.install_button.instate(["disabled"]))
            self.assertIn("Traceback", app.log.get("1.0", "end"))

            app.replace_editor('{\n invalid}', source_file)
            with self.assertRaises(json.JSONDecodeError):
                app.parse_editor()
            self.assertEqual(str(app.editor.tag_ranges("invalid")[0]), "2.0")
            app.close()
            closed = True
            saved = json.loads(settings.read_text(encoding="utf-8"))
            self.assertEqual(saved["game"], str(game))
            self.assertEqual(saved["manifest"], str(source_file))
            self.assertIn("geometry", saved)
            self.assertGreater(saved["sash"], 0)


if __name__ == "__main__":
    unittest.main()
