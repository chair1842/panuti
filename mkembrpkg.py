#!/usr/bin/env python3

import argparse
import io
import json
import os
import posixpath
import re
import stat
import sys
import tarfile

FIELD_MAX = 512
LINE_MAX = 1024
MAX_LINES = 256
MAX_FILES = 128
PATH_MAX = 256
PKGVER_MAX = 2147483647

INFO_NAME = ".embrpkg.info"
PKG_NAME = ".embrpkg.pkg"

STRING_KEYS = ("version", "description", "author", "license", "homepage")
LIST_KEYS = ("requires", "pre", "post")
KNOWN_KEYS = {"name", "pkgver", "stage"} | set(STRING_KEYS) | set(LIST_KEYS)

NAME_RE = re.compile(r"[A-Za-z0-9._+-]+")

class Error(Exception):
	pass

def reject_duplicates(pairs):
	obj = {}

	for key, value in pairs:
		if key in obj:
			raise Error("duplicate key '%s'" % key)

		obj[key] = value

	return obj


def load_config(path):
	try:
		with open(path, encoding="utf-8") as f:
			cfg = json.load(f, object_pairs_hook=reject_duplicates)
	except OSError as e:
		raise Error("cannot read file: %s" % e.strerror)
	except ValueError as e:
		raise Error("invalid JSON: %s" % e)

	if not isinstance(cfg, dict):
		raise Error("the top level must be a JSON object")

	for key in sorted(cfg):
		if key not in KNOWN_KEYS:
			raise Error("unknown key '%s'" % key)

	for key in ("name", "pkgver", "stage"):
		if key not in cfg:
			raise Error("missing required key '%s'" % key)

	return cfg


def check_text(what, value, limit):
	if not isinstance(value, str):
		raise Error("%s must be a string" % what)

	if value == "":
		raise Error("%s must not be empty" % what)

	if value != value.strip(" \t"):
		raise Error("%s must not start or end with whitespace" % what)

	for c in value:
		if (ord(c) < 32 and c != "\t") or ord(c) == 127:
			raise Error("%s contains a control character" % what)

	try:
		size = len(value.encode("utf-8"))
	except UnicodeEncodeError:
		raise Error("%s is not valid UTF-8" % what)

	if size >= limit:
		raise Error("%s is too long (at most %d bytes)" % (what, limit - 1))


def check_name(what, value):
	check_text(what, value, FIELD_MAX)

	if NAME_RE.fullmatch(value) is None or value in (".", ".."):
		raise Error("%s must only contain letters, digits and . _ + - : '%s'" % (what, value))


def check_list(what, value):
	if not isinstance(value, list):
		raise Error("%s must be a list" % what)


def validate(cfg):
	check_name("name", cfg["name"])

	pkgver = cfg["pkgver"]
	if isinstance(pkgver, bool) or not isinstance(pkgver, int):
		raise Error("pkgver must be an integer")

	if pkgver < 0 or pkgver > PKGVER_MAX:
		raise Error("pkgver must be between 0 and %d" % PKGVER_MAX)

	for key in STRING_KEYS:
		if key in cfg:
			check_text(key, cfg[key], FIELD_MAX)

	if "requires" in cfg:
		check_list("requires", cfg["requires"])
		for i, dep in enumerate(cfg["requires"]):
			check_name("requires[%d]" % i, dep)

		if len(set(cfg["requires"])) != len(cfg["requires"]):
			raise Error("requires lists a package more than once")

		if len(" ".join(cfg["requires"])) >= FIELD_MAX:
			raise Error("requires is too long (at most %d bytes)" % (FIELD_MAX - 1))

	for key in ("pre", "post"):
		if key in cfg:
			check_list(key, cfg[key])
			for i, cmd in enumerate(cfg[key]):
				check_text("%s[%d]" % (key, i), cmd, LINE_MAX - len("run "))

	check_text("stage", cfg["stage"], 4096)


def check_path(rel):
	for c in rel:
		if c.isspace() or ord(c) < 32 or ord(c) == 127 or c == "\\":
			raise Error("unsupported character in file name: %s" % rel.encode("unicode_escape").decode("ascii"))

	try:
		size = len(rel.encode("utf-8"))
	except UnicodeEncodeError:
		raise Error("file name is not valid UTF-8: {}".format(rel.encode("utf-8", "replace").decode("utf-8")))

	if size + 1 >= PATH_MAX:
		raise Error("file name is too long: %s" % rel)

	if len("file ") + size + 1 + 1 + size >= LINE_MAX:
		raise Error("file name is too long: %s" % rel)


def scan_stage(stage):
	entries = []

	def walk(abs_dir, rel_dir):
		for entry in sorted(os.scandir(abs_dir), key=lambda e: e.name):
			rel = posixpath.join(rel_dir, entry.name) if rel_dir else entry.name
			mode = entry.stat(follow_symlinks=False).st_mode

			check_path(rel)

			if stat.S_ISDIR(mode):
				entries.append((rel, True))
				walk(entry.path, rel)
			elif stat.S_ISREG(mode):
				entries.append((rel, False))
			else:
				raise Error("unsupported file type (only files and directories are allowed): %s" % rel)

	try:
		walk(stage, "")
	except OSError as e:
		raise Error("cannot read stage directory: %s" % e.strerror)

	for rel, _ in entries:
		if rel in (INFO_NAME, PKG_NAME):
			raise Error("stage must not contain %s" % rel)

	return entries


def make_info(cfg):
	lines = ["name=%s" % cfg["name"]]

	if "version" in cfg:
		lines.append("version=%s" % cfg["version"])

	lines.append("pkgver=%d" % cfg["pkgver"])

	for key in ("description", "author", "license", "homepage"):
		if key in cfg:
			lines.append("%s=%s" % (key, cfg[key]))

	if "requires" in cfg and cfg["requires"]:
		lines.append("requires=%s" % " ".join(cfg["requires"]))

	return "\n".join(lines) + "\n"


def make_pkg(cfg, entries):
	dirs = [rel for rel, is_dir in entries if is_dir]
	files = [rel for rel, is_dir in entries if not is_dir]
	lines = []

	if not files:
		raise Error("stage has no files")

	if len(files) > MAX_FILES:
		raise Error("stage has too many files (%d, at most %d)" % (len(files), MAX_FILES))

	lines += ["run " + cmd for cmd in cfg.get("pre", [])]
	lines += ["mkdir /" + d for d in dirs]
	lines += ["file %s /%s" % (f, f) for f in files]
	lines += ["run " + cmd for cmd in cfg.get("post", [])]

	if len(lines) > MAX_LINES:
		raise Error("too many commands in .embrpkg.pkg (%d, at most %d)" % (len(lines), MAX_LINES))

	return "\n".join(lines) + "\n"


def add_data(tar, name, data):
	info = tarfile.TarInfo(name)
	info.size = len(data)
	info.mode = 0o644
	tar.addfile(info, io.BytesIO(data))


def write_archive(f, stage, info, pkg, entries):
	with tarfile.open(fileobj=f, mode="w", format=tarfile.USTAR_FORMAT, encoding="utf-8") as tar:
		add_data(tar, INFO_NAME, info.encode("utf-8"))
		add_data(tar, PKG_NAME, pkg.encode("utf-8"))

		for rel, is_dir in entries:
			member = tarfile.TarInfo(rel)

			if is_dir:
				member.type = tarfile.DIRTYPE
				member.mode = 0o755
				tar.addfile(member)
			else:
				path = os.path.join(stage, *rel.split("/"))
				member.size = os.stat(path).st_size
				member.mode = 0o644

				with open(path, "rb") as src:
					tar.addfile(member, src)


def build(cfg, stage, out):
	entries = scan_stage(stage)
	info = make_info(cfg)
	pkg = make_pkg(cfg, entries)
	tmp = out + ".tmp"

	try:
		with open(tmp, "wb") as f:
			write_archive(f, stage, info, pkg, entries)

		os.replace(tmp, out)
	except (OSError, ValueError, tarfile.TarError) as e:
		try:
			os.remove(tmp)
		except OSError:
			pass

		raise Error("cannot write %s: %s" % (out, getattr(e, "strerror", None) or e))


def main():
	parser = argparse.ArgumentParser(prog="mkembrpkg", description="build an .embrpkg package from an embrpkg.json project file")
	parser.add_argument("-n", action="store_true", help="do not build the package, print .embrpkg.info and .embrpkg.pkg")
	parser.add_argument("-o", metavar="OUTPUT", help="output file (default: <name>.embrpkg next to the project file)")
	parser.add_argument("config", metavar="embrpkg.json", help="project file")
	args = parser.parse_args()

	base = os.path.dirname(os.path.abspath(args.config))

	try:
		cfg = load_config(args.config)
		validate(cfg)

		# the stage directory is relative to the project file, not to the current directory
		stage = os.path.normpath(os.path.join(base, cfg["stage"]))
		if not os.path.isdir(stage):
			raise Error("stage directory does not exist: %s" % cfg["stage"])

		if args.n:
			entries = scan_stage(stage)
			sys.stdout.write("--- %s\n%s--- %s\n%s" % (INFO_NAME, make_info(cfg), PKG_NAME, make_pkg(cfg, entries)))
			return 0

		out = args.o if args.o else os.path.join(base, cfg["name"] + ".embrpkg")
		build(cfg, stage, out)
		print("built %s" % os.path.abspath(out))
	except Error as e:
		print("mkembrpkg: %s: %s" % (args.config, e), file=sys.stderr)
		return 1

	return 0


if __name__ == "__main__":
	sys.exit(main())
