"""Check one plugin package before it goes to the D2RLoader Hub.

The tag is <hub-name>-v<version>. <hub-name> is the last part of the plugin's
Hub address. Needs Python 3.9 or later and no other package.
"""

import argparse
import json
import re
import sys
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

HUB = "https://d2rloader.net/api/v1/hub/plugins/"
OWNER_ID = "ElipYDLpvrpu6PUBRUj2SUYWAn2JZ3rh"  # RuffnecKk on the Hub
TAG = re.compile(r"([a-z0-9]+(?:-[a-z0-9]+)*)-v(\d+(?:\.\d+){1,3}(?:[+-][0-9A-Za-z.]+)?)")
DLL = re.compile(r"plugins/d2rl-[a-z0-9-]+\.dll")
ALLOWED = re.compile(
    r"(plugins|config)/[^/\\]+\.(dll|mpq|toml|json)"
    r"|plugins/RuffnecKkMapSenseMapgen\.exe"
    r"|licenses/[^/\\]+\.txt|(README|THIRD-PARTY-NOTICES)\.md"
)


class CheckError(Exception):
    pass


def split_tag(tag):
    match = TAG.fullmatch(tag)
    if not match:
        raise CheckError(f"The tag '{tag}' is not <hub-name>-v<version>, for example remote-stash-v3.0.0.")
    return match.groups()


def find_package(path):
    if path.is_file():
        return path
    packages = sorted(path.glob("*.zip"))
    if len(packages) != 1:
        raise CheckError(f"The release needs exactly one ZIP file. It has {len(packages)}.")
    return packages[0]


def check_package(path, version):
    if f"-v{version}.zip" not in path.name:
        raise CheckError(f"The file name '{path.name}' does not end in -v{version}.zip.")
    try:
        with zipfile.ZipFile(path) as package:
            if package.testzip():
                raise CheckError("The ZIP is damaged.")
            names = [name for name in package.namelist() if not name.endswith("/")]
            unexpected = [name for name in names if not ALLOWED.fullmatch(name)]
            if unexpected:
                raise CheckError(f"These files do not belong in the ZIP: {', '.join(unexpected)}")
            dlls = [name for name in names if DLL.fullmatch(name)]
            if len(dlls) != 1:
                raise CheckError("The ZIP needs exactly one plugins/d2rl-*.dll file.")
            # PluginInfo stores the version as text, so an old DLL does not contain the new version.
            if version.encode() + b"\0" not in package.read(dlls[0]):
                raise CheckError(f"{dlls[0]} is not version {version}.")
    except zipfile.BadZipFile as error:
        raise CheckError("The file is not a ZIP.") from error


def read_listing(name):
    request = urllib.request.Request(HUB + name, headers={"User-Agent": "RuffnecKk-D2RLoader-Suite"})
    try:
        with urllib.request.urlopen(request, timeout=20) as response:
            return json.load(response)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            raise CheckError(f"The Hub has no plugin named '{name}'. Create its page on the Hub first.") from error
        raise CheckError(f"The Hub answered {error.code}.") from error
    except (urllib.error.URLError, TimeoutError, ValueError) as error:
        raise CheckError(f"The Hub could not be read: {error}") from error


def check_listing(listing, version):
    if listing.get("ownerId") != OWNER_ID:
        raise CheckError("This Hub page does not belong to RuffnecKk.")
    if version in [release.get("version") for release in listing.get("releases", [])]:
        raise CheckError(f"Version {version} is already on the Hub.")
    plugin_id = str(listing.get("id", ""))
    if not re.fullmatch(r"[0-9a-f-]{36}", plugin_id):
        raise CheckError("The Hub page has no usable ID.")
    return plugin_id


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--package", required=True, type=Path, help="the ZIP, or a folder that holds one ZIP")
    parser.add_argument("--changelog", required=True, type=Path)
    parser.add_argument("--details", type=Path, help="write the upload's version and changelog here")
    parser.add_argument("--github-output", type=Path)
    options = parser.parse_args()
    try:
        name, version = split_tag(options.tag)
        package = find_package(options.package)
        check_package(package, version)
        changelog = options.changelog.read_text(encoding="utf-8").strip()
        if not changelog:
            raise CheckError("The release notes are empty. They become the Hub changelog.")
        plugin_id = check_listing(read_listing(name), version)
    except CheckError as error:
        print(f"::error::{error}")
        return 1
    if options.details:
        options.details.write_text(json.dumps({"version": version, "changelog": changelog}), encoding="utf-8")
    if options.github_output:
        with options.github_output.open("a", encoding="utf-8") as output:
            output.write(f"plugin_id={plugin_id}\npackage={package.as_posix()}\n")
    print(f"Ready: {package.name} as {name} {version}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
