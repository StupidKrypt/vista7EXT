# Work of others in VistaExt

What VistaExt contains that others made: where it is from, under which licence, and what was changed. VistaExt itself is GPL-2.0-or-later (`LICENSE.txt`). It contains no Microsoft program files.

| Where here | What | Source | Licence | Changes |
|---|---|---|---|---|
| `third_party/winapi/winapi.txt` (installed as `winapi.txt`) | names of 13,148 functions of the Windows API, their DLLs, header, first Windows and a short description | [MicrosoftDocs/sdk-api](https://github.com/MicrosoftDocs/sdk-api), commit `656e9656bfaef34dd29cd7ee9e1146aec17e924c`, © Microsoft Corporation | text: [Creative Commons Attribution 4.0](https://creativecommons.org/licenses/by/4.0/) | taken out of the pages by `tools/winapi.py`: one line for each function, descriptions shortened |
| `third_party/bearssl` (in `secvx.dll` for Vista) | BearSSL by Thomas Pornin | see `third_party/bearssl/README.vistaext` | MIT (`third_party/bearssl/LICENSE.txt`) | see `third_party/bearssl/README.vistaext` |
| `third_party/oca-apisets` | lists of names in API sets | One-Core-API-Source | GPL-2.0 | see `docs/PRIOR_ART.md` |
