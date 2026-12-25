# Work of others in VistaExt

What VistaExt contains that others made: where it is from, under which licence, and what was changed. VistaExt itself is GPL-2.0-or-later (`LICENSE.txt`). It contains no Microsoft program files.

| Where here | What | Source | Licence | Changes |
|---|---|---|---|---|
| `third_party/winapi/winapi.txt` (installed as `winapi.txt`) | names of 13,148 functions of the Windows API, their DLLs, header, first Windows and a short description | [MicrosoftDocs/sdk-api](https://github.com/MicrosoftDocs/sdk-api), commit `656e9656bfaef34dd29cd7ee9e1146aec17e924c`, © Microsoft Corporation | text: [Creative Commons Attribution 4.0](https://creativecommons.org/licenses/by/4.0/) | taken out of the pages by `tools/winapi.py`: one line for each function, descriptions shortened |
| `third_party/bearssl` (in `secvx.dll`) | BearSSL by Thomas Pornin | see `third_party/bearssl/README.vistaext` | MIT (`third_party/bearssl/LICENSE.txt`) | see `third_party/bearssl/README.vistaext` |
| `third_party/winsigs/winsigs.txt` (read when building) | names of 20,054 functions of the Windows API, their DLLs, kind of result and size of arguments | crate `windows-sys` 0.101.0 of [microsoft/windows-rs](https://github.com/microsoft/windows-rs), commit `ac9f713f12ba61f08ad93636c7b5d602988b8320`, © Microsoft Corporation | MIT (`third_party/winsigs/LICENSE.txt`) | made into a list by `tools/winsigs.py` |
| `third_party/oca-apisets` | lists of names in API sets | One-Core-API-Source | GPL-2.0 | see `docs/PRIOR_ART.md` |
| `src/cabvx/lzms.c` (in `cabvx.dll` for Vista and 7) | what the LZMS format looks like: the numbers of symbols and states, tables, the order of the decisions, the rule for x86 code | [7-Zip](https://github.com/ip7z/7zip) 24.07, commit `a7a1d4a241492e81f659a920f7379c193593ebc6`: `CPP/7zip/Compress/LzmsDecoder.cpp` and `.h`, © Igor Pavlov (whose file says that it is based on a description of LZMS from wimlib; nothing was taken from wimlib itself) | LGPL-2.1-or-later | written anew in C, with every read and write checked; the packer is VistaExt's own |
