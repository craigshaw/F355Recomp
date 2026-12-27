"""Exercise connected-execution failures without touching successful capture artifacts."""
import argparse
import contextlib
import io
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

from connected import compare, write_json


def check(output,executable):
    manifest=json.loads((output/"connected.json").read_text())
    checks=[]
    with tempfile.TemporaryDirectory(prefix="f355-connected-check-") as directory:
        temp=Path(directory)
        for item in output.iterdir():
            if item.name in ("connected.json","connected.cpp","aot-boundaries.bin") or item.name.endswith(("-entry.state.bin","-entry.ram.bin","-aot.ram.bin")):
                shutil.copyfile(item,temp/item.name)
        trace=(temp/"aot-boundaries.bin").read_bytes()
        # A valid-shaped trace with one incorrect CPU word must fail comparison.
        damaged=bytearray(trace);damaged[20]^=1
        (temp/"aot-boundaries.bin").write_bytes(damaged)
        with contextlib.redirect_stdout(io.StringIO()):
            try: compare(temp)
            except SystemExit as error:
                if error.code!=1: raise
            else: raise ValueError("Corrupted boundary state was accepted")
        checks.append({"test":"corrupt_cpu_boundary","rejected":True})
        (temp/"aot-boundaries.bin").write_bytes(trace)
        ram_path=temp/"region-0-aot.ram.bin"
        with ram_path.open("r+b") as f:
            f.seek(0x800000);value=f.read(1)[0];f.seek(0x800000);f.write(bytes([value^1]))
        with contextlib.redirect_stdout(io.StringIO()):
            try: compare(temp)
            except SystemExit as error:
                if error.code!=1: raise
            else: raise ValueError("Corrupted final RAM was accepted")
        checks.append({"test":"corrupt_final_ram","rejected":True})

        def rejects(label,region,offset,replacement,message):
            path=temp/f"region-{region}-entry.ram.bin"
            original=path.read_bytes()
            modified=bytearray(original);modified[offset:offset+len(replacement)]=replacement
            path.write_bytes(modified)
            try:
                result=subprocess.run([str(executable.resolve()),str(temp)],capture_output=True,text=True,timeout=20)
                if result.returncode!=1 or message not in result.stderr:
                    raise ValueError(f"{label}: expected diagnostic {message!r}; got {result.returncode}, {result.stderr}")
                checks.append({"test":label,"rejected":True,"ram_offset":offset,"replacement_hex":replacement.hex(),"diagnostic":result.stderr.strip()})
            finally: path.write_bytes(original)

        start=manifest["regions"][0]["entry"]
        rejects("stale_code",0,(start&0x1fffffff)-0x0c000000,b"\xff\xff","compiled code bytes changed")
        # These two mutations specifically target the documented startup plan.
        if [r["name"] for r in manifest["regions"]]!=["startup-copy-and-clear","startup-first-call"]:
            raise ValueError("Native mutation checks currently require the default startup regions")
        rejects("unknown_call_target",1,0x445c,struct.pack("<I",0x8c090000),"unknown guest-PC destination")
        rejects("dispatch_budget",0,0x100d8,struct.pack("<I",0x8c00c000),"region dispatch budget exhausted")
    write_json(output/"connected-negative-checks.json",checks)
    print(f"{len(checks)} connected failure checks passed")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("output",type=Path);p.add_argument("executable",type=Path)
    a=p.parse_args();check(a.output,a.executable)
