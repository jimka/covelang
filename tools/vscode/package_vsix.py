# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Packages the VS Code extension as a .vsix file, with Python's standard library only: no vsce, npm or network.

Usage: package_vsix.py editors/vscode LICENSE build/cove.vsix

A .vsix is a zip file holding the extension's files under `extension/`, a manifest `extension.vsixmanifest` and the
content types `[Content_Types].xml`, which VS Code reads when it installs the file.
"""

import json
import sys
import zipfile
from pathlib import Path
from xml.sax.saxutils import escape

MANIFEST: str = """<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="{name}" Version="{version}" Publisher="{publisher}" />
    <DisplayName>{display}</DisplayName>
    <Description xml:space="preserve">{description}</Description>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="{engine}" />
      <Property Id="Microsoft.VisualStudio.Code.ExtensionKind" Value="workspace" />
    </Properties>
    <License>extension/LICENSE.txt</License>
    <Icon>extension/{icon}</Icon>
  </Metadata>
  <Installation><InstallationTarget Id="Microsoft.VisualStudio.Code" /></Installation>
  <Dependencies />
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" />
    <Asset Type="Microsoft.VisualStudio.Services.Content.License" Path="extension/LICENSE.txt" Addressable="true" />
    <Asset Type="Microsoft.VisualStudio.Services.Icons.Default" Path="extension/{icon}" Addressable="true" />
  </Assets>
</PackageManifest>
"""

CONTENT_TYPES: str = """<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json" />
  <Default Extension=".js" ContentType="application/javascript" />
  <Default Extension=".png" ContentType="image/png" />
  <Default Extension=".py" ContentType="text/plain" />
  <Default Extension=".txt" ContentType="text/plain" />
  <Default Extension=".vsixmanifest" ContentType="text/xml" />
</Types>
"""


def manifest(package: dict) -> str:
    """
    The vsixmanifest for the extension that package.json describes.
    """
    return MANIFEST.format(
        name=escape(package["name"]),
        version=escape(package["version"]),
        publisher=escape(package["publisher"]),
        display=escape(package["displayName"]),
        description=escape(package["description"]),
        icon=escape(package["icon"]),
        engine=escape(package["engines"]["vscode"]),
    )


def main() -> None:
    """
    Write the .vsix named on the command line.
    """
    if len(sys.argv) != 4:
        sys.exit("usage: package_vsix.py EXTENSION_DIR LICENSE OUT.vsix")

    source, license_file, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    package = json.loads((source / "package.json").read_text())
    out.parent.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as vsix:
        vsix.writestr("extension.vsixmanifest", manifest(package))
        vsix.writestr("[Content_Types].xml", CONTENT_TYPES)
        vsix.write(license_file, "extension/LICENSE.txt")

        for file in sorted(source.rglob("*")):
            if file.is_file() and "__pycache__" not in file.parts:
                vsix.write(file, "extension/" + file.relative_to(source).as_posix())


if __name__ == "__main__":
    main()
