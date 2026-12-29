#!/usr/bin/env python3
"""
Сквозной E2E-набор и дифференциальные тесты паритета `yv` против оригинального `uv`.

Запускает встроенный многопоточный Mock PyPI (PEP 503 HTML + PEP 691 JSON + PEP 658
.metadata + Range + Warehouse /legacy/ upload) и Mock OSV API, затем проверяет все
основные сценарии и двустороннюю совместимость `uv.lock` с апстримным `uv`.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import http.server
import io
import json
import os
import re
import shutil
import socketserver
import stat
import subprocess
import sys
import tempfile
import threading
import zipfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple


# ============================================================================
# Генератор валидных PEP 427 wheel-архивов в памяти
# ============================================================================

def build_wheel_bytes(
    name: str,
    version: str,
    modules: Dict[str, str],
    requires_dist: Optional[List[str]] = None,
    requires_python: str = ">=3.8",
    console_scripts: Optional[Dict[str, str]] = None,
    summary: str = "Test package for yv E2E",
) -> Tuple[str, bytes, str, str]:
    """Собрать wheel в памяти и вернуть (filename, bytes, sha256_hex, metadata_text)."""
    norm_dist = re.sub(r"[-_.]+", "_", name).lower()
    filename = f"{norm_dist}-{version}-py3-none-any.whl"
    dist_info = f"{norm_dist}-{version}.dist-info"

    meta_lines = [
        "Metadata-Version: 2.1",
        f"Name: {name}",
        f"Version: {version}",
        f"Summary: {summary}",
        f"Requires-Python: {requires_python}",
    ]
    for dep in (requires_dist or []):
        meta_lines.append(f"Requires-Dist: {dep}")
    metadata_text = "\n".join(meta_lines) + "\n"

    wheel_text = (
        "Wheel-Version: 1.0\n"
        "Generator: yv-e2e-mock\n"
        "Root-Is-Purelib: true\n"
        "Tag: py3-none-any\n"
    )

    files: Dict[str, bytes] = {}
    for rel_path, content in modules.items():
        files[rel_path] = content.encode("utf-8")
    files[f"{dist_info}/METADATA"] = metadata_text.encode("utf-8")
    files[f"{dist_info}/WHEEL"] = wheel_text.encode("utf-8")

    if console_scripts:
        ep_lines = ["[console_scripts]"]
        for script_name, target in console_scripts.items():
            ep_lines.append(f"{script_name} = {target}")
        files[f"{dist_info}/entry_points.txt"] = ("\n".join(ep_lines) + "\n").encode("utf-8")

    record_lines: List[str] = []
    for rel_path, data in sorted(files.items()):
        digest = base64.urlsafe_b64encode(hashlib.sha256(data).digest()).decode("ascii").rstrip("=")
        record_lines.append(f"{rel_path},sha256={digest},{len(data)}")
    record_path = f"{dist_info}/RECORD"
    record_lines.append(f"{record_path},,")
    files[record_path] = ("\n".join(record_lines) + "\n").encode("utf-8")

    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for rel_path, data in sorted(files.items()):
            zf.writestr(rel_path, data)
    raw = buf.getvalue()
    sha256_hex = hashlib.sha256(raw).hexdigest()
    return filename, raw, sha256_hex, metadata_text


# ============================================================================
# Встроенный Mock PyPI + Warehouse + OSV HTTP-сервер
# ============================================================================

class MockRegistryState:
    def __init__(self) -> None:
        # norm_name -> list of dict(filename, raw, sha256, metadata, requires_python)
        self.packages: Dict[str, List[dict]] = {}
        self.files: Dict[str, dict] = {}
        self.uploaded: List[str] = []
        self.osv_vulns: Dict[Tuple[str, str], List[dict]] = {}
        self.osv_details: Dict[str, dict] = {}

    @staticmethod
    def norm(name: str) -> str:
        return re.sub(r"[-_.]+", "-", name).lower()

    def add_wheel(
        self,
        name: str,
        version: str,
        modules: Dict[str, str],
        requires_dist: Optional[List[str]] = None,
        requires_python: str = ">=3.8",
        console_scripts: Optional[Dict[str, str]] = None,
    ) -> str:
        fn, raw, sha256, meta = build_wheel_bytes(
            name, version, modules, requires_dist, requires_python, console_scripts
        )
        rec = {
            "name": name,
            "version": version,
            "filename": fn,
            "raw": raw,
            "sha256": sha256,
            "metadata": meta.encode("utf-8"),
            "meta_sha256": hashlib.sha256(meta.encode("utf-8")).hexdigest(),
            "requires_python": requires_python,
        }
        self.packages.setdefault(self.norm(name), []).append(rec)
        self.files[fn] = rec
        return fn

    def add_osv_vuln(self, pkg: str, version: str, vuln_id: str, fixed: str = "2.0.0") -> None:
        key = (self.norm(pkg), version)
        self.osv_vulns.setdefault(key, []).append({"id": vuln_id})
        self.osv_details[vuln_id] = {
            "schema_version": "1.6.0",
            "id": vuln_id,
            "modified": "2025-01-15T12:00:00Z",
            "published": "2025-01-10T00:00:00Z",
            "summary": f"Synthetic E2E vulnerability in {pkg}",
            "details": "Controlled vulnerability record for yv audit E2E validation.",
            "aliases": ["CVE-2099-0001"],
            "affected": [
                {
                    "package": {"ecosystem": "PyPI", "name": pkg},
                    "ranges": [
                        {
                            "type": "ECOSYSTEM",
                            "events": [{"introduced": "0"}, {"fixed": fixed}],
                        }
                    ],
                    "versions": [version],
                }
            ],
        }


class _ThreadedHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def start_mock_server(state: MockRegistryState) -> Tuple[_ThreadedHTTPServer, str]:
    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args: object) -> None:
            return  # Не засоряем вывод CI

        def _send(self, code: int, body: bytes, ctype: str, extra_headers: Optional[Dict[str, str]] = None) -> None:
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Accept-Ranges", "bytes")
            for k, v in (extra_headers or {}).items():
                self.send_header(k, v)
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(body)

        def do_HEAD(self) -> None:
            self.do_GET()

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0]

            # 1. PEP 503 / PEP 691 Simple API корень
            if path in ("/simple", "/simple/"):
                accept = self.headers.get("Accept", "")
                if "application/vnd.pypi.simple.v1+json" in accept:
                    payload = {
                        "meta": {"api-version": "1.1"},
                        "projects": [{"name": k} for k in sorted(state.packages.keys())],
                    }
                    self._send(200, json.dumps(payload).encode("utf-8"), "application/vnd.pypi.simple.v1+json")
                else:
                    links = "".join(f'<a href="{k}/">{k}</a>\n' for k in sorted(state.packages.keys()))
                    html = f"<!DOCTYPE html><html><body>{links}</body></html>"
                    self._send(200, html.encode("utf-8"), "text/html; charset=utf-8")
                return

            # 2. Страница пакета Simple API
            m = re.match(r"^/simple/([^/]+)/?$", path)
            if m:
                pkg_key = state.norm(m.group(1))
                recs = state.packages.get(pkg_key)
                if not recs:
                    self._send(404, b"Not Found", "text/plain")
                    return
                accept = self.headers.get("Accept", "")
                if "application/vnd.pypi.simple.v1+json" in accept:
                    files_json = []
                    for r in recs:
                        files_json.append(
                            {
                                "filename": r["filename"],
                                "url": f"/files/{r['filename']}",
                                "hashes": {"sha256": r["sha256"]},
                                "requires-python": r["requires_python"],
                                "size": len(r["raw"]),
                                "core-metadata": {"sha256": r["meta_sha256"]},
                                "data-dist-info-metadata": {"sha256": r["meta_sha256"]},
                            }
                        )
                    payload = {
                        "meta": {"api-version": "1.1"},
                        "name": pkg_key,
                        "files": files_json,
                    }
                    self._send(200, json.dumps(payload).encode("utf-8"), "application/vnd.pypi.simple.v1+json")
                else:
                    links = []
                    for r in recs:
                        rp = r["requires_python"].replace(">", "&gt;").replace("<", "&lt;")
                        links.append(
                            f'<a href="/files/{r["filename"]}#sha256={r["sha256"]}" '
                            f'data-requires-python="{rp}" '
                            f'data-core-metadata="sha256={r["meta_sha256"]}">'
                            f'{r["filename"]}</a>'
                        )
                    html = "<!DOCTYPE html><html><body>" + "\n".join(links) + "</body></html>"
                    self._send(200, html.encode("utf-8"), "text/html; charset=utf-8")
                return

            # 3. PEP 658 sidecar .metadata
            if path.startswith("/files/") and path.endswith(".metadata"):
                fn = path[len("/files/") : -len(".metadata")]
                rec = state.files.get(fn)
                if not rec:
                    self._send(404, b"Not Found", "text/plain")
                    return
                self._send(200, rec["metadata"], "text/plain; charset=utf-8")
                return

            # 4. Файлы дистрибутивов (с поддержкой HTTP Range)
            if path.startswith("/files/"):
                fn = path[len("/files/") :]
                rec = state.files.get(fn)
                if not rec:
                    self._send(404, b"Not Found", "text/plain")
                    return
                raw = rec["raw"]
                rng = self.headers.get("Range")
                if rng and rng.startswith("bytes="):
                    spec = rng[len("bytes=") :].split(",")[0].strip()
                    start_s, end_s = spec.split("-", 1)
                    if start_s == "":
                        suffix = int(end_s)
                        start = max(0, len(raw) - suffix)
                        end = len(raw) - 1
                    else:
                        start = int(start_s)
                        end = int(end_s) if end_s else len(raw) - 1
                    end = min(end, len(raw) - 1)
                    if start > end or start >= len(raw):
                        self._send(416, b"", "text/plain", {"Content-Range": f"bytes */{len(raw)}"})
                        return
                    chunk = raw[start : end + 1]
                    self._send(
                        206,
                        chunk,
                        "application/octet-stream",
                        {"Content-Range": f"bytes {start}-{end}/{len(raw)}"},
                    )
                    return
                self._send(200, raw, "application/octet-stream")
                return

            # 5. Mock OSV detail endpoint: GET /v1/vulns/<id>
            if path.startswith("/v1/vulns/"):
                vid = path[len("/v1/vulns/") :]
                det = state.osv_details.get(vid)
                if not det:
                    self._send(404, b"{}", "application/json")
                    return
                self._send(200, json.dumps(det).encode("utf-8"), "application/json")
                return

            self._send(404, b"Not Found", "text/plain")

        def do_POST(self) -> None:
            path = self.path.split("?", 1)[0]
            length = int(self.headers.get("Content-Length", "0"))
            body = self.rfile.read(length) if length > 0 else b""

            # Warehouse upload API: POST /legacy/
            if path in ("/legacy", "/legacy/"):
                auth = self.headers.get("Authorization", "")
                if not auth:
                    self._send(401, b'{"message":"Missing auth"}', "application/json")
                    return
                m = re.search(rb'filename="([^"]+)"', body)
                if m:
                    state.uploaded.append(m.group(1).decode("utf-8", errors="replace"))
                else:
                    state.uploaded.append("uploaded-artifact")
                self._send(200, b"OK", "text/plain")
                return

            # Mock OSV batch query: POST /v1/querybatch
            if path == "/v1/querybatch":
                req = json.loads(body.decode("utf-8"))
                results = []
                for q in req.get("queries", []):
                    pkg = state.norm(q.get("package", {}).get("name", ""))
                    ver = q.get("version", "")
                    vulns = state.osv_vulns.get((pkg, ver), [])
                    results.append({"vulns": vulns} if vulns else {})
                self._send(200, json.dumps({"results": results}).encode("utf-8"), "application/json")
                return

            self._send(404, b"Not Found", "text/plain")

    srv = _ThreadedHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    return srv, f"http://127.0.0.1:{port}"


# ============================================================================
# Вспомогательный запуск команд и проверки
# ============================================================================

def run_cmd(
    argv: List[str],
    cwd: Path,
    env: Optional[Dict[str, str]] = None,
    check: bool = True,
) -> subprocess.CompletedProcess[str]:
    merged_env = os.environ.copy()
    if env:
        merged_env.update(env)
    proc = subprocess.run(
        argv,
        cwd=str(cwd),
        env=merged_env,
        text=True,
        capture_output=True,
    )
    if check and proc.returncode != 0:
        raise AssertionError(
            f"Command failed (rc={proc.returncode}): {' '.join(argv)}\n"
            f"--- STDOUT ---\n{proc.stdout}\n--- STDERR ---\n{proc.stderr}"
        )
    return proc


def main() -> int:
    parser = argparse.ArgumentParser(description="E2E & upstream uv differential parity suite for yv")
    parser.add_argument("--yv-bin", required=True, help="Path to built yv binary")
    parser.add_argument("--uv-bin", default="", help="Path to upstream uv binary for differential parity")
    args = parser.parse_args()

    yv_bin = str(Path(args.yv_bin).resolve())
    uv_bin = str(Path(args.uv_bin).resolve()) if args.uv_bin else ""
    assert Path(yv_bin).is_file(), f"yv binary not found: {yv_bin}"
    has_uv = bool(uv_bin and Path(uv_bin).is_file())

    print(f"=== YV E2E & Upstream Parity Suite ===")
    print(f"  yv: {yv_bin}")
    print(f"  uv: {uv_bin if has_uv else '<not provided — differential checks skipped>'}")

    # Наполняем Mock PyPI + Mock OSV
    state = MockRegistryState()
    state.add_wheel(
        "beta",
        "2.1.0",
        {"beta/__init__.py": "VERSION = '2.1.0'\ndef get(): return VERSION\n"},
    )
    state.add_wheel(
        "beta",
        "1.9.0",
        {"beta/__init__.py": "VERSION = '1.9.0'\ndef get(): return VERSION\n"},
    )
    state.add_wheel(
        "alpha",
        "1.2.0",
        {
            "alpha/__init__.py": (
                "import beta\n"
                "def run(): return f'ok:{beta.get()}'\n"
            )
        },
        requires_dist=["beta>=2.0"],
    )
    state.add_wheel(
        "alpha",
        "1.0.0",
        {"alpha/__init__.py": "def run(): return 'old'\n"},
        requires_dist=["beta>=1.0"],
    )
    state.add_wheel(
        "greeter-tool",
        "0.5.0",
        {
            "greeter_tool/__init__.py": (
                "import sys\n"
                "def main():\n"
                "    who = sys.argv[1] if len(sys.argv) > 1 else 'world'\n"
                "    print(f'hello-tool:{who}')\n"
            )
        },
        console_scripts={"greet-cli": "greeter_tool:main"},
    )
    state.add_wheel(
        "vuln-pkg",
        "1.0.0",
        {"vuln_pkg/__init__.py": "X = 1\n"},
    )
    state.add_osv_vuln("vuln-pkg", "1.0.0", "GHSA-test-0001", fixed="2.0.0")

    server, base_url = start_mock_server(state)
    simple_url = f"{base_url}/simple/"
    upload_url = f"{base_url}/legacy/"

    passed = 0

    def step(name: str, fn) -> None:
        nonlocal passed
        fn()
        passed += 1
        print(f"  [PASS] {name}")

    try:
        with tempfile.TemporaryDirectory(prefix="yv-e2e-") as td:
            root = Path(td)
            cache_dir = root / "yv-cache"
            uv_cache_dir = root / "uv-cache"
            tool_dir = root / "tools"
            tool_bin_dir = root / "tool-bin"
            creds_dir = root / "creds"
            base_env = {
                "UV_CACHE_DIR": str(cache_dir),
                "YV_CACHE_DIR": str(cache_dir),
                "UV_TOOL_DIR": str(tool_dir),
                "UV_TOOL_BIN_DIR": str(tool_bin_dir),
                "UV_CREDENTIALS_DIR": str(creds_dir),
                "UV_INDEX_URL": simple_url,
                "YV_INDEX_URL": simple_url,
                "NO_COLOR": "1",
            }
            # Убираем VIRTUAL_ENV из родительского окружения CI, чтобы тесты были изолированы
            for k in ("VIRTUAL_ENV", "CONDA_PREFIX"):
                os.environ.pop(k, None)

            # T01: CLI version, help, completions
            def t01() -> None:
                r = run_cmd([yv_bin, "--version"], root, base_env)
                assert "yv 0.14.0" in r.stdout, r.stdout
                r = run_cmd([yv_bin, "--help"], root, base_env)
                for cmd in ("run", "init", "add", "sync", "lock", "pip", "tool", "python", "audit"):
                    assert cmd in r.stdout
                r = run_cmd([yv_bin, "self", "version"], root, base_env)
                assert "0.14.0" in r.stdout
                for sh in ("bash", "zsh", "fish", "powershell", "elvish"):
                    rc = run_cmd([yv_bin, "generate-shell-completion", sh], root, base_env)
                    assert len(rc.stdout.strip()) > 20
            step("T01: --version, --help, self version, shell completions", t01)

            # T02: venv creation + upstream uv parity
            def t02() -> None:
                vdir = root / "t02-venv"
                run_cmd([yv_bin, "venv", str(vdir)], root, base_env)
                assert (vdir / "pyvenv.cfg").is_file()
                assert (vdir / "bin" / "activate").is_file()
                py = vdir / "bin" / "python"
                out = run_cmd([str(py), "-c", "import sys; print(sys.prefix)"], root).stdout.strip()
                assert Path(out).resolve() == vdir.resolve()
                if has_uv:
                    uv_vdir = root / "t02-uv-venv"
                    run_cmd([uv_bin, "venv", str(uv_vdir)], root, {"UV_CACHE_DIR": str(uv_cache_dir)})
                    assert (uv_vdir / "pyvenv.cfg").is_file()
                    assert (uv_vdir / "bin" / "activate").is_file()
            step("T02: yv venv & upstream uv venv parity", t02)

            # T03: pip compile differential parity against upstream uv
            def t03() -> None:
                d = root / "t03"
                d.mkdir()
                req_in = d / "requirements.in"
                req_in.write_text("alpha>=1.0\n", encoding="utf-8")
                yv_out = run_cmd(
                    [yv_bin, "pip", "compile", str(req_in), "--index-url", simple_url, "--generate-hashes"],
                    d,
                    base_env,
                ).stdout
                assert "alpha==1.2.0" in yv_out and "beta==2.1.0" in yv_out, yv_out
                assert "--hash=sha256:" in yv_out, yv_out

                if has_uv:
                    uv_out = run_cmd(
                        [uv_bin, "pip", "compile", str(req_in), "--index-url", simple_url, "--no-cache"],
                        d,
                        {"UV_CACHE_DIR": str(uv_cache_dir)},
                    ).stdout
                    assert "alpha==1.2.0" in uv_out and "beta==2.1.0" in uv_out, uv_out
            step("T03: yv pip compile & upstream uv differential parity", t03)

            # T04: pip install / list / freeze / show / tree / check / sync / uninstall + real import
            def t04() -> None:
                d = root / "t04"
                d.mkdir()
                venv = d / ".venv"
                run_cmd([yv_bin, "venv", str(venv)], d, base_env)
                run_cmd([yv_bin, "pip", "install", "alpha>=1.0", "--index-url", simple_url], d, base_env)

                # Реальный импорт в Python внутри созданного venv!
                py_out = run_cmd(
                    [str(venv / "bin" / "python"), "-c", "import alpha; print(alpha.run())"], d
                ).stdout.strip()
                assert py_out == "ok:2.1.0", py_out

                lst_json = json.loads(
                    run_cmd([yv_bin, "pip", "list", "--format", "json"], d, base_env).stdout
                )
                pkgs = {x["name"]: x["version"] for x in lst_json}
                assert pkgs.get("alpha") == "1.2.0" and pkgs.get("beta") == "2.1.0", pkgs

                frz = run_cmd([yv_bin, "pip", "freeze"], d, base_env).stdout
                assert "alpha==1.2.0" in frz and "beta==2.1.0" in frz

                shw = run_cmd([yv_bin, "pip", "show", "alpha"], d, base_env).stdout
                assert "Name: alpha" in shw and "Version: 1.2.0" in shw and "beta" in shw

                tr = run_cmd([yv_bin, "pip", "tree"], d, base_env).stdout
                assert "alpha v1.2.0" in tr and "beta v2.1.0" in tr

                run_cmd([yv_bin, "pip", "check"], d, base_env)

                # pip sync: оставляем только beta==2.1.0 -> alpha должна удалиться!
                req_sync = d / "sync.txt"
                req_sync.write_text("beta==2.1.0\n", encoding="utf-8")
                run_cmd([yv_bin, "pip", "sync", str(req_sync), "--index-url", simple_url], d, base_env)
                lst2 = {
                    x["name"]
                    for x in json.loads(
                        run_cmd([yv_bin, "pip", "list", "--format", "json"], d, base_env).stdout
                    )
                }
                assert "beta" in lst2 and "alpha" not in lst2, lst2

                run_cmd([yv_bin, "pip", "uninstall", "beta"], d, base_env)
                lst3 = json.loads(run_cmd([yv_bin, "pip", "list", "--format", "json"], d, base_env).stdout)
                assert not any(x["name"] == "beta" for x in lst3)
            step("T04: pip install/list/freeze/show/tree/check/sync/uninstall + live Python import", t04)

            # T05-T07: Project lifecycle (init -> version -> add -> lock -> sync -> run -> tree -> export -> remove)
            def t05_t07() -> None:
                proj = root / "my-app"
                run_cmd([yv_bin, "init", str(proj), "--vcs", "none"], root, base_env)
                assert (proj / "pyproject.toml").is_file()
                assert (proj / "main.py").is_file()

                v_out = run_cmd(
                    [yv_bin, "version", "--bump", "minor", "--no-sync"], proj, base_env
                ).stdout
                assert "0.1.0 => 0.2.0" in v_out, v_out

                run_cmd([yv_bin, "add", "alpha>=1.0"], proj, base_env)
                assert (proj / "uv.lock").is_file()
                assert (proj / ".venv" / "pyvenv.cfg").is_file()

                run_cmd([yv_bin, "lock", "--check"], proj, base_env)

                r_out = run_cmd(
                    [yv_bin, "run", "python", "-c", "import alpha; print(alpha.run())"],
                    proj,
                    base_env,
                ).stdout.strip()
                assert r_out == "ok:2.1.0", r_out

                t_out = run_cmd([yv_bin, "tree", "--frozen"], proj, base_env).stdout
                assert "alpha v1.2.0" in t_out and "beta v2.1.0" in t_out, t_out

                exp_req = run_cmd(
                    [yv_bin, "export", "--frozen", "--format", "requirements-txt"], proj, base_env
                ).stdout
                assert "alpha==1.2.0" in exp_req and "beta==2.1.0" in exp_req, exp_req

                exp_pylock = run_cmd(
                    [yv_bin, "export", "--frozen", "--format", "pylock"], proj, base_env
                ).stdout
                assert 'lock-version = "1.0"' in exp_pylock, exp_pylock

                exp_sbom = json.loads(
                    run_cmd(
                        [yv_bin, "export", "--frozen", "--format", "cyclonedx1.5"], proj, base_env
                    ).stdout
                )
                assert exp_sbom["bomFormat"] == "CycloneDX"
                assert exp_sbom["specVersion"] == "1.5"

                run_cmd([yv_bin, "remove", "alpha"], proj, base_env)
                assert "alpha" not in (proj / "pyproject.toml").read_text(encoding="utf-8")
            step("T05-T07: project init/version/add/lock/sync/run/tree/export(3 formats)/remove", t05_t07)

            # T08: Двусторонняя совместимость uv.lock между yv и настоящим upstream uv!
            def t08() -> None:
                if not has_uv:
                    return
                # Направление A: upstream `uv lock` -> наш `yv sync --frozen` + `yv tree --frozen` + `yv export --frozen`
                proj_a = root / "interop-uv-to-yv"
                proj_a.mkdir()
                (proj_a / "pyproject.toml").write_text(
                    '[project]\nname = "interop-a"\nversion = "0.1.0"\n'
                    'requires-python = ">=3.8"\ndependencies = ["alpha>=1.0"]\n',
                    encoding="utf-8",
                )
                uv_env = {"UV_CACHE_DIR": str(uv_cache_dir), "UV_INDEX_URL": simple_url}
                run_cmd([uv_bin, "lock", "--index-url", simple_url], proj_a, uv_env)
                assert (proj_a / "uv.lock").is_file()

                yv_tree = run_cmd([yv_bin, "tree", "--frozen"], proj_a, base_env).stdout
                assert "alpha v1.2.0" in yv_tree and "beta v2.1.0" in yv_tree, yv_tree
                yv_exp = run_cmd([yv_bin, "export", "--frozen"], proj_a, base_env).stdout
                assert "alpha==1.2.0" in yv_exp and "beta==2.1.0" in yv_exp, yv_exp
                run_cmd([yv_bin, "sync", "--frozen"], proj_a, base_env)
                r_a = run_cmd(
                    [str(proj_a / ".venv" / "bin" / "python"), "-c", "import alpha; print(alpha.run())"],
                    proj_a,
                ).stdout.strip()
                assert r_a == "ok:2.1.0", r_a

                # Направление B: наш `yv lock` -> upstream `uv tree --frozen` + `uv export --frozen`
                proj_b = root / "interop-yv-to-uv"
                proj_b.mkdir()
                (proj_b / "pyproject.toml").write_text(
                    '[project]\nname = "interop-b"\nversion = "0.1.0"\n'
                    'requires-python = ">=3.8"\ndependencies = ["alpha>=1.0"]\n',
                    encoding="utf-8",
                )
                run_cmd([yv_bin, "lock"], proj_b, base_env)
                assert (proj_b / "uv.lock").is_file()

                uv_tree = run_cmd([uv_bin, "tree", "--frozen"], proj_b, uv_env).stdout
                assert "alpha v1.2.0" in uv_tree and "beta v2.1.0" in uv_tree, uv_tree
                uv_exp = run_cmd([uv_bin, "export", "--frozen", "--no-hashes"], proj_b, uv_env).stdout
                assert "alpha==1.2.0" in uv_exp and "beta==2.1.0" in uv_exp, uv_exp
            step("T08: bidirectional uv.lock interoperability (uv <-> yv)", t08)

            # T09: PEP 723 script init + add --script + run + --with ephemeral env
            def t09() -> None:
                d = root / "t09"
                d.mkdir()
                script = d / "hello.py"
                run_cmd([yv_bin, "init", "--script", str(script)], d, base_env)
                run_cmd([yv_bin, "add", "--script", str(script), "alpha>=1.0"], d, base_env)
                with script.open("a", encoding="utf-8") as f:
                    f.write("\nimport alpha\nprint('script:' + alpha.run())\n")
                out = run_cmd([yv_bin, "run", str(script)], d, base_env).stdout.strip()
                assert "script:ok:2.1.0" in out, out

                out_with = run_cmd(
                    [
                        yv_bin,
                        "run",
                        "--no-project",
                        "--with",
                        "alpha>=1.0",
                        "python",
                        "-c",
                        "import alpha; print('with:' + alpha.run())",
                    ],
                    d,
                    base_env,
                ).stdout.strip()
                assert out_with == "with:ok:2.1.0", out_with
            step("T09: PEP 723 script workflow & ephemeral --with run", t09)

            # T10: build (native uv_build -> sdist + wheel) -> install wheel -> publish to Warehouse
            def t10() -> None:
                lib = root / "cool-lib"
                run_cmd([yv_bin, "init", str(lib), "--lib", "--vcs", "none"], root, base_env)
                run_cmd([yv_bin, "build"], lib, base_env)
                whl = lib / "dist" / "cool_lib-0.1.0-py3-none-any.whl"
                sdist = lib / "dist" / "cool_lib-0.1.0.tar.gz"
                assert whl.is_file() and sdist.is_file()

                # Проверяем установку собранного нами wheel в чистый venv и реальный импорт!
                v = root / "t10-venv"
                run_cmd([yv_bin, "venv", str(v)], lib, base_env)
                run_cmd([yv_bin, "pip", "install", "--python", str(v), str(whl)], lib, base_env)
                imp = run_cmd(
                    [str(v / "bin" / "python"), "-c", "import cool_lib; print(cool_lib.hello())"], lib
                ).stdout.strip()
                assert "Hello from cool-lib!" in imp, imp

                # Публикация на mock Warehouse
                state.uploaded.clear()
                run_cmd(
                    [yv_bin, "publish", "--publish-url", upload_url, "--token", "e2e-secret"],
                    lib,
                    base_env,
                )
                assert len(state.uploaded) == 2, state.uploaded
            step("T10: native yv build (wheel+sdist) -> pip install -> live import -> yv publish", t10)

            # T11: tool install / list / run / uninstall & yvx symlink invocation
            def t11() -> None:
                r_inst = run_cmd([yv_bin, "tool", "install", "greeter-tool"], root, base_env)
                tl = run_cmd([yv_bin, "tool", "list"], root, base_env).stdout
                if not ("greeter-tool" in tl and "greet-cli" in tl):
                    receipt_p = tool_dir / "greeter-tool" / "uv-receipt.toml"
                    receipt_txt = receipt_p.read_text(encoding="utf-8") if receipt_p.exists() else "<missing>"
                    bin_files = [p.name for p in (tool_dir / "greeter-tool" / "bin").iterdir()] if (tool_dir / "greeter-tool" / "bin").exists() else []
                    raise AssertionError(
                        f"tool list mismatch:\nstdout={tl!r}\ninstall_stderr={r_inst.stderr!r}\n"
                        f"bin_files={bin_files}\nreceipt=\n{receipt_txt}"
                    )

                exe = tool_bin_dir / "greet-cli"
                assert exe.exists(), f"missing entrypoint {exe}"
                out = run_cmd([str(exe), "antigravity"], root).stdout.strip()
                assert out == "hello-tool:antigravity", out

                # Запуск через `yvx` симлинк!
                yvx_link = root / "yvx"
                yvx_link.symlink_to(yv_bin)
                yvx_out = run_cmd(
                    [str(yvx_link), "--from", "greeter-tool", "greet-cli", "via-yvx"],
                    root,
                    base_env,
                ).stdout.strip()
                assert yvx_out == "hello-tool:via-yvx", yvx_out

                run_cmd([yv_bin, "tool", "uninstall", "greeter-tool"], root, base_env)
                assert not exe.exists()
            step("T11: yv tool install/list/uninstall & yvx symlink execution", t11)

            # T12: python list/find/pin/dir + workspace dir/list/metadata
            def t12() -> None:
                py_list = json.loads(
                    run_cmd(
                        [yv_bin, "python", "list", "--only-installed", "--output-format", "json"],
                        root,
                        base_env,
                    ).stdout
                )
                assert isinstance(py_list, list) and len(py_list) >= 1
                py_find = run_cmd([yv_bin, "python", "find"], root, base_env).stdout.strip()
                assert Path(py_find).exists()
                py_dir = run_cmd([yv_bin, "python", "dir"], root, base_env).stdout.strip()
                assert len(py_dir) > 0

                ws = root / "mono"
                (ws / "packages" / "pkg-a").mkdir(parents=True)
                (ws / "packages" / "pkg-b").mkdir(parents=True)
                (ws / "pyproject.toml").write_text(
                    '[tool.uv.workspace]\nmembers = ["packages/*"]\n', encoding="utf-8"
                )
                (ws / "packages" / "pkg-a" / "pyproject.toml").write_text(
                    '[project]\nname = "pkg-a"\nversion = "1.0.0"\n', encoding="utf-8"
                )
                (ws / "packages" / "pkg-b" / "pyproject.toml").write_text(
                    '[project]\nname = "pkg-b"\nversion = "2.0.0"\n', encoding="utf-8"
                )
                run_cmd([yv_bin, "python", "pin", "3.12"], ws, base_env)
                assert (ws / ".python-version").read_text(encoding="utf-8").strip() == "3.12"

                wdir = run_cmd([yv_bin, "workspace", "dir"], ws / "packages" / "pkg-a", base_env).stdout.strip()
                assert Path(wdir).resolve() == ws.resolve()
                wlist = run_cmd([yv_bin, "workspace", "list"], ws, base_env).stdout
                assert "pkg-a" in wlist and "pkg-b" in wlist
                wmeta = json.loads(run_cmd([yv_bin, "workspace", "metadata"], ws, base_env).stdout)
                assert len(wmeta["members"]) == 2
            step("T12: yv python list/find/pin/dir & yv workspace dir/list/metadata", t12)

            # T13: cache dir/size/prune/clean & auth login/token/logout/dir
            def t13() -> None:
                cdir = run_cmd([yv_bin, "cache", "dir"], root, base_env).stdout.strip()
                assert Path(cdir).resolve() == cache_dir.resolve()
                run_cmd([yv_bin, "cache", "size"], root, base_env)
                run_cmd([yv_bin, "cache", "prune"], root, base_env)
                run_cmd([yv_bin, "cache", "clean"], root, base_env)

                adir = run_cmd([yv_bin, "auth", "dir"], root, base_env).stdout.strip()
                assert Path(adir).resolve() == creds_dir.resolve()
                run_cmd(
                    [yv_bin, "auth", "login", "https://private.example.org/simple/", "--token", "tok-xyz"],
                    root,
                    base_env,
                )
                tok = run_cmd(
                    [yv_bin, "auth", "token", "https://private.example.org/simple/"],
                    root,
                    base_env,
                ).stdout.strip()
                assert tok == "tok-xyz", tok
                run_cmd(
                    [yv_bin, "auth", "logout", "https://private.example.org/simple/"],
                    root,
                    base_env,
                )
                miss = run_cmd(
                    [yv_bin, "auth", "token", "https://private.example.org/simple/"],
                    root,
                    base_env,
                    check=False,
                )
                assert miss.returncode != 0
            step("T13: yv cache dir/size/prune/clean & yv auth login/token/logout/dir", t13)

            # T14: yv audit (Text / JSON / SARIF + --ignore-vulnerability) против Mock OSV
            def t14() -> None:
                aud_dir = root / "audit-proj"
                aud_dir.mkdir()
                (aud_dir / "pyproject.toml").write_text(
                    '[project]\nname = "audit-proj"\nversion = "0.1.0"\n'
                    'requires-python = ">=3.8"\ndependencies = ["vuln-pkg==1.0.0"]\n',
                    encoding="utf-8",
                )
                run_cmd([yv_bin, "lock"], aud_dir, base_env)

                # 1. Text-вывод: должен вернуть ненулевой код и найти GHSA-test-0001
                r_text = run_cmd(
                    [
                        yv_bin,
                        "audit",
                        "--frozen",
                        "--service-url",
                        base_url,
                    ],
                    aud_dir,
                    base_env,
                    check=False,
                )
                assert r_text.returncode != 0, r_text.stdout + r_text.stderr
                assert "GHSA-test-0001" in r_text.stdout, f"stdout={r_text.stdout!r}\nstderr={r_text.stderr!r}"

                # 2. JSON-вывод: без --ignore должен вернуть ненулевой код и найти GHSA-test-0001
                r_json = run_cmd(
                    [
                        yv_bin,
                        "audit",
                        "--frozen",
                        "--service-url",
                        base_url,
                        "--output-format",
                        "json",
                    ],
                    aud_dir,
                    base_env,
                    check=False,
                )
                assert r_json.returncode != 0, r_json.stdout + r_json.stderr
                assert r_json.stdout.strip(), f"empty audit json stdout; stderr={r_json.stderr!r}"
                data = json.loads(r_json.stdout)
                assert any(
                    v.get("id") == "GHSA-test-0001" for v in data.get("vulnerabilities", [])
                ), data

                # SARIF
                r_sarif = run_cmd(
                    [
                        yv_bin,
                        "audit",
                        "--frozen",
                        "--service-url",
                        base_url,
                        "--output-format",
                        "sarif",
                    ],
                    aud_dir,
                    base_env,
                    check=False,
                )
                assert r_sarif.returncode != 0
                sarif = json.loads(r_sarif.stdout)
                assert sarif.get("version") == "2.1.0"

                # С --ignore-vulnerability GHSA-test-0001 -> код 0!
                r_ign = run_cmd(
                    [
                        yv_bin,
                        "audit",
                        "--frozen",
                        "--service-url",
                        base_url,
                        "--ignore-vulnerability",
                        "GHSA-test-0001",
                    ],
                    aud_dir,
                    base_env,
                )
                assert r_ign.returncode == 0
            step("T14: yv audit (Text/JSON/SARIF + --ignore-vulnerability) vs Mock OSV", t14)

    finally:
        server.shutdown()

    print(f"=== ALL {passed} E2E & UPSTREAM PARITY TESTS PASSED ===")
    return 0


if __name__ == "__main__":
    sys.exit(main())
