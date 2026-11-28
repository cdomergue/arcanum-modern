#!/usr/bin/env python3
"""Desktop manager for Renaissance world-update packages. Run alongside package.py."""
from datetime import datetime
import hashlib
import importlib.util
import json
import os
from pathlib import Path
from queue import Empty, Queue
import tempfile
from threading import Thread
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
from tkinter.scrolledtext import ScrolledText
import traceback

spec = importlib.util.spec_from_file_location("rwpkg", Path(__file__).with_name("package.py"))
backend = importlib.util.module_from_spec(spec)
spec.loader.exec_module(backend)

TEMPLATE = dict(format="renaissance-world-update", format_version=1, package_id="my-update",
                version="1.0", revision=1, module="Arcanum", min_abi=1, max_abi=1,
                requires=[], resources=[], operations=[])


def pretty(data):
    return json.dumps(data, indent=2, ensure_ascii=False) + "\n"


def read_manifest(folder):
    path = backend.resource_file(folder, "manifest.json")
    return json.loads(path.read_text(encoding="utf-8-sig"))


def atomic_text(path, content):
    fd, name = tempfile.mkstemp(prefix=".rwpkg-", dir=path.parent)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            stream.write(content)
        os.replace(name, path)
    finally:
        Path(name).unlink(missing_ok=True)


def resource_hash(folder, resource):
    return hashlib.sha256(backend.resource_file(folder, resource["path"]).read_bytes()).hexdigest()


def inspect_package(folder, game):
    problem = None
    try:
        manifest, _ = backend.load_package(folder)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        problem = (str(exc), traceback.format_exc())
        manifest = read_manifest(folder)
    for group, limit in (("resources", backend.MAX_RESOURCES), ("operations", backend.MAX_OPERATIONS),
                         ("requires", backend.MAX_DEPENDENCIES)):
        if len(manifest.get(group, [])) > limit:
            raise ValueError(f"Too many entries in {group} (maximum {limit})")
    resources = []
    for resource in manifest.get("resources", []):
        status = "Verified"
        if problem:
            try:
                if resource_hash(folder, resource) != resource.get("sha256"):
                    status = "Checksum mismatch"
            except (OSError, ValueError) as exc:
                status = str(exc)
        resources.append((resource["path"], status, resource.get("sha256", "")))
    entries = {}
    if game:
        root = backend.registry_root(game)
        entries = backend.registry_read(root, "bundled.mes")
        entries.update(backend.registry_read(root))
    dependencies = []
    for dep in manifest.get("requires", []):
        key = dep["package_id"]
        status = "Choose a game folder"
        if game:
            status = "Missing"
            if key in entries:
                active = backend.registered_manifest(root, entries[key])
                revision = int(active["revision"])
                compatible = (revision >= int(dep["min_revision"]) and
                              active["module"].casefold() == manifest["module"].casefold())
                status = f"{'Satisfied' if compatible else 'Incompatible'} · {active['module']} r{revision}"
        dependencies.append((key, dep["min_revision"], status))
    operations = []
    for op in manifest.get("operations", []):
        size = "—" if problem else len(backend.encode_operation(op, int(manifest["revision"])))
        operations.append((op.get("id"), op.get("kind"), op.get("revision"), size))
    return manifest, operations, resources, dependencies, problem


def registry_report(game):
    root = backend.registry_root(game)
    installed = backend.registry_read(root)
    bundled = backend.registry_read(root, "bundled.mes")
    lines = []
    for label, registry in (("Installed", installed), ("Bundled", bundled)):
        lines.append(label)
        lines.extend(f"  {value}" + (" (overridden)" if label == "Bundled" and key in installed else "")
                     for key, value in sorted(registry.items()))
        if not registry:
            lines.append("  No entries")
    lines.append("\nInstallation log")
    log = root / "install.log"
    if log.is_file():
        with log.open("rb") as stream:
            stream.seek(max(0, log.stat().st_size - 32768))
            lines.extend(stream.read().decode("utf-8", errors="replace").splitlines()[-20:])
    else:
        lines.append("  No installations logged")
    return "\n".join(lines), root, {**bundled, **installed}


def output_suggestion(source):
    base = source.with_name(source.name + "-package")
    candidate = base
    suffix = 2
    while candidate.exists():
        candidate = base.with_name(f"{base.name}-{suffix}")
        suffix += 1
    return str(candidate)


def help_text():
    return "\n".join([
        "World-update format · ABI 1", "",
        f"Maximum package or resource size: {backend.MAX_BYTES // 1048576} MiB",
        f"Dependencies: {backend.MAX_DEPENDENCIES}   Resources: {backend.MAX_RESOURCES}   Operations: {backend.MAX_OPERATIONS}",
        "", "Migration-safe fields", *sorted(backend.FIELDS),
        "", "Allowed flag bits", *(f"{name}: {mask:#05x}" for name, mask in backend.FLAG_BITS.items()),
        "", "Global indices (upper bound excluded)",
        *(f"{name}: {limit}" for name, limit in backend.GLOBAL_LIMITS.items()),
        "Quest indices start at 1000. Terminal choices cannot be reset.",
        "", "Operation codes", *(f"{code}   {kind}" for kind, code in backend.KINDS.items()),
    ])


def hint(error):
    message = str(error).lower()
    if "digest" in message or "sha-256" in message or "runtime" in message:
        return "Check the source files and recompile the intended manifest into a new folder."
    if "dependency" in message or "overlap" in message:
        return "Review the required revisions and the active packages under Game Registry."
    if "revision" in message or "published" in message:
        return "Keep published history intact and give new operations a higher revision."
    if "output" in message:
        return "Choose a new output directory."
    if isinstance(error, json.JSONDecodeError):
        return f"Check JSON syntax at line {error.lineno}, column {error.colno}."
    if isinstance(error, OSError):
        return "Check the selected path and its read or write permissions."
    return "Review the paths, manifest fields and format limits in Help."


def readonly(parent):
    widget = ScrolledText(parent, wrap="word", height=6, width=50, state="disabled")
    widget.pack(fill="both", expand=True)
    return widget


def display(widget, content):
    widget.configure(state="normal")
    widget.delete("1.0", "end")
    widget.insert("1.0", content)
    widget.configure(state="disabled")


def table(parent, columns):
    frame = ttk.Frame(parent)
    tree = ttk.Treeview(frame, columns=columns, show="headings", selectmode="browse", height=5)
    for name in columns:
        tree.heading(name, text=name)
        tree.column(name, width=130, minwidth=60)
    scroll = ttk.Scrollbar(frame, command=tree.yview)
    tree.configure(yscrollcommand=scroll.set)
    scroll.pack(side="right", fill="y")
    tree.pack(fill="both", expand=True)
    return frame, tree


class PackageManager:
    def __init__(self, root, settings=None):
        self.root = root
        self.settings = settings or Path.home() / ".rwpkg_gui.json"
        try:
            state = json.loads(self.settings.read_text(encoding="utf-8"))
            if not isinstance(state, dict):
                state = {}
        except (ValueError, OSError):
            state = {}
        self.root.title("Renaissance World Update Manager")
        self.root.minsize(670, 490)
        try:
            self.root.geometry(state.get("geometry", "940x690"))
        except tk.TclError:
            self.root.geometry("940x690")
        self.paths = {name: tk.StringVar(value=state.get(name, "")) for name in ("package", "game", "source", "output")}
        self.busy = False
        self.events = Queue()
        self.lockable = []
        self.review = None
        self.confirm = tk.BooleanVar()
        self.operations = []
        self.editor_path = None
        self.last_manifest = state.get("manifest", "")
        self.dirty = False
        self.panes = ttk.Panedwindow(root, orient="vertical")
        self.panes.pack(fill="both", expand=True, padx=8, pady=8)
        self.tabs = ttk.Notebook(self.panes)
        self.panes.add(self.tabs, weight=4)
        log_frame = ttk.Labelframe(self.panes, text="Activity")
        self.panes.add(log_frame, weight=1)
        self.log = readonly(log_frame)
        for tag, color in (("error", "#aa2222"), ("warning", "#856000"), ("success", "#146329")):
            self.log.tag_configure(tag, foreground=color)
        self.build_inspector()
        self.build_compiler()
        self.build_installer()
        self.build_registry()
        self.build_editor()
        display(readonly(self.tab("Help")), help_text())
        for name in ("game", "package"):
            self.paths[name].trace_add("write", self.paths_changed)
        self.paths_changed()
        self.root.report_callback_exception = self.callback_error
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.root.after(50, self.poll)
        fraction = state.get("sash", 0.74)
        if isinstance(fraction, (float, int)) and 0.1 <= fraction <= 0.95:
            def restore(event):
                if event.height > 1:
                    self.panes.unbind("<Configure>", binding)
                    self.root.after_idle(lambda: self.panes.sashpos(0, round(self.panes.winfo_height() * fraction)))
            binding = self.panes.bind("<Configure>", restore)

    def tab(self, title):
        frame = ttk.Frame(self.tabs, padding=8)
        self.tabs.add(frame, text=title)
        return frame

    def button(self, parent, title, command):
        item = ttk.Button(parent, text=title, command=command)
        item.pack(side="left", padx=(0, 6))
        self.lockable.append(item)
        return item

    def row(self, parent):
        row = ttk.Frame(parent)
        row.pack(fill="x", pady=(0, 6))
        return row

    def path_row(self, parent, label, key):
        row = self.row(parent)
        ttk.Label(row, text=label, width=16).pack(side="left")
        entry = ttk.Entry(row, textvariable=self.paths[key])
        entry.pack(side="left", fill="x", expand=True, padx=5)
        self.lockable.append(entry)
        self.button(row, "Browse…", lambda: self.browse(key))

    def browse(self, key):
        if key == "output":
            value = filedialog.asksaveasfilename(title="Name a new package folder", parent=self.root,
                                                  initialfile=Path(self.paths[key].get()).name)
        else:
            value = filedialog.askdirectory(parent=self.root, mustexist=True, title=f"Choose {key} folder",
                                            initialdir=self.paths[key].get() or None)
        if value:
            self.paths[key].set(value)
            if key == "source":
                self.run("Suggest output folder", lambda: output_suggestion(Path(value)), self.paths["output"].set)

    def path(self, name):
        value = self.paths[name].get().strip()
        if not value:
            raise ValueError(f"Choose the {name} folder first")
        return Path(value).expanduser()

    def build_inspector(self):
        frame = self.tab("Package")
        self.path_row(frame, "Package folder", "package")
        self.path_row(frame, "Game folder", "game")
        self.button(self.row(frame), "Inspect package", self.inspect)
        self.metadata = ttk.Label(frame, wraplength=650)
        self.metadata.pack(anchor="w", pady=(0, 6))
        pages = ttk.Notebook(frame)
        pages.pack(fill="both", expand=True)
        self.tables = {}
        for title, columns in (("Operations", ("ID", "Opcode", "Revision", "Bytes")),
                               ("Resources", ("Path", "Verification", "SHA-256")),
                               ("Dependencies", ("Package", "Minimum revision", "Active composition"))):
            pane, tree = table(pages, columns)
            self.tables[title] = tree
            pages.add(pane, text=title)
        for event in ("<Return>", "<Double-1>"):
            self.tables["Operations"].bind(event, self.operation_details)

    def inspect(self):
        self.clear_inspection()
        folder = self.path("package")
        game = self.paths["game"].get().strip()
        self.run("Inspect package", lambda: inspect_package(folder, game), self.show_inspection)

    def show_inspection(self, result):
        manifest, operations, resources, dependencies, problem = result
        self.metadata.configure(text=f"{manifest['package_id']}   ·   {manifest['version']}   ·   {manifest['module']}   ·   "
                                     f"Revision {manifest['revision']}   ·   ABI {manifest.get('min_abi', 1)}–{manifest.get('max_abi', 1)}"
                                     + ("   ·   Validation failed" if problem else "   ·   Verified"))
        self.operations = manifest.get("operations", [])
        for name, rows in (("Operations", operations), ("Resources", resources), ("Dependencies", dependencies)):
            tree = self.tables[name]
            tree.delete(*tree.get_children())
            for i, row in enumerate(rows):
                tree.insert("", "end", iid=str(i), values=row)
        if problem:
            self.message(problem[0] + "\n" + hint(ValueError(problem[0])) + "\n" + problem[1], "error")
            return False

    def operation_details(self, event):
        tree = self.tables["Operations"]
        row = tree.identify_row(event.y) if event.type == tk.EventType.ButtonPress else tree.focus()
        if not row:
            return
        op = self.operations[int(row)]
        dialog = tk.Toplevel(self.root)
        dialog.title(f"Operation · {op.get('id')}")
        dialog.transient(self.root)
        dialog.geometry("570x440")
        encoded = tree.set(row, "Bytes")
        details = dict(opcode=backend.KINDS.get(op.get("kind")), encoded_bytes=encoded,
                       selector=op.get("selector", {"kind": "none"}), mask=op.get("mask", 0), operation=op)
        display(readonly(dialog), pretty(details))
        ttk.Button(dialog, text="Close", command=dialog.destroy).pack(pady=5)
        dialog.grab_set()
        dialog.bind("<Escape>", lambda event: dialog.destroy())

    def build_compiler(self):
        frame = self.tab("Compilation")
        self.path_row(frame, "Source folder", "source")
        self.path_row(frame, "New output folder", "output")
        row = self.row(frame)
        self.button(row, "Validate manifest", self.validate)
        self.button(row, "Compile package", self.compile)
        ttk.Label(frame, text="Compilation reads manifest.json and its declared resources from the source folder.").pack(anchor="w")

    def validate(self):
        source = self.path("source")
        self.run("Validate manifest", lambda: len(backend.compile_manifest(read_manifest(source), source)),
                 lambda size: self.message(f"Validated runtime size: {size:,} bytes", "success"))

    def compile(self):
        source, dest = self.path("source"), self.path("output")
        self.run("Compile package", lambda: backend.compile_package(source / "manifest.json", dest),
                 lambda path: self.paths["package"].set(str(path)))

    def build_installer(self):
        frame = self.tab("Installation")
        self.path_row(frame, "Package folder", "package")
        self.path_row(frame, "Game folder", "game")
        row = self.row(frame)
        self.button(row, "Run preflight", self.preflight)
        self.approval = ttk.Checkbutton(row, text="I confirm this installation", variable=self.confirm,
                                        command=self.install_state)
        self.approval.pack(side="left", padx=6)
        self.install_button = self.button(row, "Install package", self.install)
        self.plan_text = readonly(frame)

    def paths_changed(self, *_):
        self.review = None
        self.confirm.set(False)
        self.install_state()
        display(self.plan_text, "Run preflight to review the selected package and game folder.")
        self.clear_inspection()
        display(self.registry_text, "")

    def clear_inspection(self):
        self.metadata.configure(text="")
        for tree in self.tables.values():
            tree.delete(*tree.get_children())
        self.operations = []

    def install_state(self):
        ready = self.review is not None and not self.busy
        self.approval.state(["!disabled" if ready else "disabled"])
        self.install_button.state(["!disabled" if ready and self.confirm.get() else "disabled"])

    def preflight(self):
        folder, game = self.path("package"), self.path("game")
        self.review = None
        self.confirm.set(False)
        display(self.plan_text, "")
        self.run("Preflight", lambda: backend.preflight_install(folder, game), self.show_plan)

    def show_plan(self, plan):
        self.review = plan.runtime
        key = plan.manifest["package_id"]
        active = plan.previous
        lines = [f"{key}   ·   {plan.manifest['module']}   ·   revision {plan.manifest['revision']}",
                 f"Previous revision: {active or 'new installation'}", f"Destination: {plan.target}",
                 "", "Active packages after installation"]
        lines.extend(f"  {name} · {entry['module']} r{entry['revision']}" for name, entry in sorted(plan.entries.items()))
        display(self.plan_text, "\n".join(lines))
        self.install_state()

    def install(self):
        if self.review is None or not self.confirm.get():
            return
        folder, game, expected = self.path("package"), self.path("game"), self.review
        self.review = None
        self.confirm.set(False)
        def work():
            return backend.install_package(folder, game, expected_runtime=expected,
                                           progress=lambda line: self.events.put(("progress", line)))
        self.run("Install package", work, lambda path: display(self.plan_text, f"Installed at {path}"))

    def build_registry(self):
        frame = self.tab("Game Registry")
        self.path_row(frame, "Game folder", "game")
        row = self.row(frame)
        self.button(row, "Read registry", lambda: self.registry(False))
        self.button(row, "Validate composition", lambda: self.registry(True))
        self.registry_text = readonly(frame)

    def registry(self, validate):
        display(self.registry_text, "")
        game = self.path("game")
        def work():
            summary, root, active = registry_report(game)
            if validate:
                self.events.put(("registry", summary))
                entries = {key: backend.registered_manifest(root, path) for key, path in active.items()}
                backend.validate_composition(entries)
                summary += "\n\nComposition verified."
            return summary
        self.run("Validate composition" if validate else "Read registry", work, lambda value: display(self.registry_text, value))


    def build_editor(self):
        frame = self.tab("Manifest")
        row = self.row(frame)
        self.button(row, "New", self.new_manifest)
        self.button(row, "Open…", self.open_manifest)
        self.button(row, "Save as…", self.save_manifest)
        self.button(row, "Refresh SHA-256", self.refresh_hashes)
        self.editor_label = ttk.Label(frame, text="New manifest")
        self.editor_label.pack(anchor="w")
        body = ttk.Frame(frame)
        body.pack(fill="both", expand=True)
        self.gutter = tk.Canvas(body, width=48, highlightthickness=0)
        self.gutter.pack(side="left", fill="y")
        self.editor = tk.Text(body, wrap="none", undo=True, width=30, height=8)
        scroll = ttk.Scrollbar(body, command=self.editor.yview)
        scroll.pack(side="right", fill="y")
        horizontal = ttk.Scrollbar(body, orient="horizontal", command=self.editor.xview)
        horizontal.pack(side="bottom", fill="x")
        self.editor.pack(fill="both", expand=True)
        def scroll_changed(first, last):
            scroll.set(first, last)
            self.draw_numbers()
        self.editor.configure(yscrollcommand=scroll_changed, xscrollcommand=horizontal.set)
        self.editor.tag_configure("invalid", background="#ffd1ce", foreground="#341010")
        self.editor.bind("<Configure>", lambda event: self.draw_numbers())
        self.editor.bind("<<Modified>>", self.modified)
        self.replace_editor(pretty(TEMPLATE), None)

    def draw_numbers(self):
        self.gutter.delete("all")
        line = int(self.editor.index("@0,0").split(".")[0])
        while True:
            info = self.editor.dlineinfo(f"{line}.0")
            if not info:
                break
            self.gutter.create_text(43, info[1], anchor="ne", text=str(line), font=self.editor["font"])
            line += 1

    def modified(self, event=None):
        if self.editor.edit_modified():
            self.dirty = True
            self.editor.edit_modified(False)
            self.editor.tag_remove("invalid", "1.0", "end")
            self.editor_label.configure(text=f"{self.editor_path or 'New manifest'} (unsaved)")
            self.draw_numbers()

    def replace_editor(self, content, path, dirty=False):
        self.editor.delete("1.0", "end")
        self.editor.insert("1.0", content)
        self.editor.edit_reset()
        self.editor.edit_modified(False)
        self.editor_path = path
        if path:
            self.last_manifest = str(path)
        self.dirty = dirty
        self.editor_label.configure(text=f"{path or 'New manifest'}" + (" (unsaved)" if dirty else ""))

    def can_replace(self):
        return not self.dirty or messagebox.askyesno("Unsaved manifest", "Discard unsaved changes?", parent=self.root)

    def new_manifest(self):
        if self.can_replace():
            self.replace_editor(pretty(TEMPLATE), None)

    def open_manifest(self):
        last = Path(self.last_manifest) if self.last_manifest else None
        name = filedialog.askopenfilename(parent=self.root, title="Open authoring manifest",
                                          initialdir=last.parent if last else None,
                                          initialfile=last.name if last else None,
                                          filetypes=[("JSON manifest", "*.json"), ("All files", "*")])
        if not name or not self.can_replace():
            return
        path = Path(name)
        def opened(content):
            self.replace_editor(content, path)
            self.paths["source"].set(str(path.parent))
            self.parse_editor()
        self.run("Open manifest", lambda: path.read_text(encoding="utf-8-sig"), opened)

    def parse_editor(self):
        content = self.editor.get("1.0", "end-1c")
        try:
            data = json.loads(content)
        except json.JSONDecodeError as exc:
            self.editor.tag_remove("invalid", "1.0", "end")
            self.editor.tag_add("invalid", f"{exc.lineno}.0", f"{exc.lineno}.end+1c")
            self.editor.see(f"{exc.lineno}.{exc.colno - 1}")
            raise
        if not isinstance(data, dict):
            raise ValueError("A manifest must be a JSON object")
        return data

    def save_manifest(self):
        self.parse_editor()
        name = filedialog.asksaveasfilename(parent=self.root, defaultextension=".json",
                                            initialdir=self.editor_path.parent if self.editor_path else None,
                                            initialfile=self.editor_path.name if self.editor_path else "manifest.json")
        if name:
            path = Path(name)
            content = self.editor.get("1.0", "end-1c")
            def saved(_):
                self.replace_editor(content, path)
                self.paths["source"].set(str(path.parent))
            self.run("Save manifest", lambda: atomic_text(path, content), saved)

    def refresh_hashes(self):
        manifest = self.parse_editor()
        folder = self.editor_path.parent if self.editor_path else self.path("source")
        def work():
            for resource in manifest.get("resources", []):
                resource["sha256"] = resource_hash(folder, resource)
            return pretty(manifest)
        self.run("Refresh resource checksums", work, lambda value: self.replace_editor(value, self.editor_path, dirty=True))

    def message(self, line, tag=""):
        self.log.configure(state="normal")
        self.log.insert("end", datetime.now().strftime("%H:%M:%S  ") + line + "\n", tag)
        self.log.see("end")
        self.log.configure(state="disabled")

    def run(self, label, work, done):
        if self.busy:
            return
        self.busy = True
        self.message(label + "…")
        for widget in self.lockable:
            widget.state(["disabled"])
        self.editor.configure(state="disabled")
        self.install_state()
        def worker():
            try:
                result = work()
            except Exception as exc:
                self.events.put(("failure", f"{label}: {exc}\n{hint(exc)}\n{traceback.format_exc()}"))
            else:
                self.events.put(("done", (done, result, label)))
        Thread(target=worker, name="rwpkg-worker").start()

    def poll(self):
        try:
            while True:
                kind, payload = self.events.get_nowait()
                if kind == "progress":
                    self.message(payload)
                    continue
                if kind == "registry":
                    display(self.registry_text, payload)
                    continue
                self.busy = False
                for widget in self.lockable:
                    widget.state(["!disabled"])
                self.editor.configure(state="normal")
                self.install_state()
                if kind == "failure":
                    self.message(payload, "error")
                else:
                    done, result, label = payload
                    if done(result) is not False:
                        self.message(label + " complete", "success")
        except Empty:
            pass
        except Exception as exc:
            self.callback_error(type(exc), exc, exc.__traceback__)
        finally:
            self.root.after(50, self.poll)

    def callback_error(self, kind, error, trace):
        self.message(f"{error}\n{hint(error)}\n" + "".join(traceback.format_exception(kind, error, trace)), "error")

    def close(self):
        if self.busy:
            self.message("Wait for the current operation to finish before closing.", "warning")
            return
        if not self.can_replace():
            return
        state = {name: var.get() for name, var in self.paths.items()}
        state.update(manifest=self.last_manifest, geometry=self.root.geometry(), sash=self.panes.sashpos(0) / max(1, self.panes.winfo_height()))
        try:
            atomic_text(self.settings, pretty(state))
        except OSError as exc:
            messagebox.showwarning("Preferences could not be saved", str(exc), parent=self.root)
        self.root.destroy()


if __name__ == "__main__":
    root = tk.Tk()
    app = PackageManager(root)
    root.mainloop()
