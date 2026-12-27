"""Prove the validator rejects deliberate CPU and RAM corruption in a known-good run."""
import argparse
import contextlib
import io
import json
from pathlib import Path
import shutil
import struct
import tempfile

from compare import compare


def check(suite,oracle):
    original=(suite/"aot-results.bin").read_bytes()
    # Find an actual RAM change to corrupt; do not manufacture an invalid file.
    cursor=12
    ram_byte=None
    for _ in range(struct.unpack_from("<I",original,8)[0]):
        cursor+=4+69*4
        count=struct.unpack_from("<I",original,cursor)[0]; cursor+=4
        if count and ram_byte is None: ram_byte=cursor+4
        cursor+=count*5
    if ram_byte is None: raise ValueError("Suite lacks a memory-write result")
    checks=[]
    with tempfile.TemporaryDirectory(prefix="f355-validator-") as directory:
        temp=Path(directory)
        for name in ("suite.json","suite.bin","generated.cpp"):
            shutil.copyfile(suite/name,temp/name)
        for label,offset in (("cpu_register",16),("ram_byte",ram_byte)):
            damaged=bytearray(original); damaged[offset]^=1
            path=temp/"damaged.bin"; path.write_bytes(damaged)
            try:
                with contextlib.redirect_stdout(io.StringIO()): compare(temp,oracle,path)
            except SystemExit as error:
                if error.code!=1: raise
                report=json.loads((temp/"validation.json").read_text())
                if report["passed"] or not report["mismatches"]: raise ValueError("Corruption was not identified")
                checks.append({"mutation":label,"rejected":True,"first_mismatch":report["mismatches"][0]})
            else:
                raise ValueError(f"Validator accepted corrupted {label}")
    (suite/"comparator-checks.json").write_text(json.dumps(checks,indent=2)+"\n",encoding="utf-8")
    print("Comparator rejected deliberate CPU-register and RAM-byte mismatches")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("suite",type=Path); p.add_argument("oracle_directory",type=Path)
    a=p.parse_args(); check(a.suite,a.oracle_directory)
