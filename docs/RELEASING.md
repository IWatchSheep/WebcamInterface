# Publishing the Windows release

For the Author. **Every step marked with (P) needs the Author's explicit permission at that time.** What was tested and what is open is in [RELEASE_CHECKLIST.md](RELEASE_CHECKLIST.md).

## What is published

Exactly the files of release candidate 1. They are the ones tested on both PCs, so **never build or pack them again**: new files would have other checksums and would be untested.

| File in `out/release_upload` | SHA-256 |
|---|---|
| `WebcamInterface-SDK-1.0.0-win64.zip` | `7880ef289ebaaaf017b1d5ad0e35f8f51f41b0cd8161c01e5b922020986f8110` |
| `WebcamViewer-1.0.0-win64.zip` | `30dce49217734d492dfe6b3bb395c1200e9e5b99d0912daddb2e31f610239fd8` |
| `qtbase-everywhere-src-6.12.1.tar.xz` | `cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53` |
| `SHA256SUMS.txt` | The three lines above |

**Not published:** the Linux SDK, the development previews, and the test kit, which holds the viewer again and is only for H12.

## Which kind of release

| | Prerelease | Stable release |
|---|---|---|
| When | No suitable PC for H12, and the Author decides to publish anyway | H12 is passed |
| Tag | `v1.0.0-rc.1` | `v1.0.0` |
| GitHub | *Set as a pre-release* ticked, not "latest" | *Set as the latest release* |
| Text | [RELEASE_NOTES.md](RELEASE_NOTES.md) as it is | Without "release candidate 1", the box at the top and "a PC without Visual Studio (H12)" under *Not tested*. H12 is added under *Tested* |

**Decided by the Author on 2026-12-31:** the first release is the prerelease `v1.0.0-rc.1`, with H12 named as untested.

**Version numbers**

- If H12 passes and nothing has to change, the stable `v1.0.0` uses the same files again.
- If something has to change before the stable release, the next candidate is `v1.0.0-rc.2`, then `rc.3` and so on. Its new files need their own tests.
- `v1.0.1` is only for corrections after the stable `v1.0.0`.
- The files of rc.1 are named `1.0.0`, without `rc.1`, because they are kept exactly as tested. So the tag and the checksum tell which candidate a file is from. Files of a later candidate get its number in their name, for example `WebcamInterface-SDK-1.0.0-rc.2-win64.zip`.

## Test H12

On a physical Windows PC, best with Windows 11, that has never had Visual Studio, Qt or CLion. No virtual machine and no Windows Sandbox. Use `WebcamInterface-TestKit-1.0.0-win64.zip` (`77c957bd...`) from `out/release_candidate_1`, and follow part A of its `TESTING_GUIDE.md` **before anything is installed**. Then try the viewer and the SDK probe with a camera, which needs its own permission.

H12 passes only if the viewer runs without installing anything, the SDK runs with at most the Visual C++ Redistributable, and both work with the camera. Copy the `results` folder back, also after a failure.

## Licence duties

This is a reading of the licences, not legal advice. The reasons are in [VIEWER.md](VIEWER.md#qt-and-its-licence).

| Part | Duty | State |
|---|---|---|
| Qt 6.12.1, LGPL version 3 | Licence texts of the LGPL and GPL version 3, and of the parts from other projects | In the viewer ZIP, folder `licenses` |
| | A notice that is easy to see | `NOTICE.txt`, the **About** button and the release text |
| | The complete source of exactly this version | **Upload it in the same release as the viewer.** Never remove it while the viewer can be downloaded. If the viewer is offered anywhere else, offer the source there too |
| | People may replace the Qt files and examine the program | Separate DLLs. No terms may be added that forbid it |
| Microsoft Visual C++ runtime | Pass on only the unchanged files that Microsoft allows, together with the program | In the viewer ZIP, signed by Microsoft |
| This project, The Unlicense | None | `LICENSE` is in every package |

The SDK contains no Qt.

## Steps

**1. Check, changes nothing.** The working folder must be clean, and no packaged source may differ from the commit the files were made from:

```powershell
git status --short
git diff --stat e69734b HEAD -- src include tools testkit viewer cmake CMakeLists.txt docs/SDK.md LICENSE
pwsh -NoProfile -File tools/check_packages.ps1 -Release out/release_candidate_1 -Qt C:/Qt/6.12.1/msvc2022_64 -Library 72a05835e98b7419bcd0df730d9644eb8bc1af0fa5153ad873e451183f45922f
Get-FileHash out/release_upload/*
```

The first two commands must print nothing, the third `Result: OK`. Use your own Qt folder. The checksums must be those above.

**2. Finish the documents.** Set the heading and date in `CHANGELOG.md`. For rc.1 this is done; correct the date if it is published on another day. For a stable release, also change the release text as described above and record H12. Commit locally.

**3. (P) Push the branch,** and look at it on GitHub:

```powershell
git push -u origin development/second-pc
```

**4. (P) Merge into `main`.** It only moves forward, and Git refuses if `main` has changed:

```powershell
git switch main
git pull --ff-only
git merge --ff-only development/second-pc
git push origin main
```

**5. (P) Tag.** For a stable release, use `v1.0.0`:

```powershell
git tag -a v1.0.0-rc.1 -m "Webcam Interface 1.0.0, release candidate 1"
git push origin v1.0.0-rc.1
```

**Who can see it.** On 2026-12-31 the repository on GitHub was private. A release there is seen only by people with access, and the links in the README do not work for others. To publish for everyone, make the repository public first: *Settings > General > Danger Zone > Change repository visibility*. This is (P) too. It shows the whole history, all branches and all tags, and what others have copied by then cannot be taken back.

**6. Prepare a draft on GitHub.** *Releases > Draft a new release*, choose the existing tag, paste the release text, and upload the four files from `out/release_upload`. Tick *Set as a pre-release* if it is one. Press **Save draft**. Nobody else can see it yet, but the files are already sent to GitHub, so this step is (P) too.

**7. (P) Publish** after checking the draft: the right tag, the prerelease mark, four files, Qt's source among them, and who can see the repository.

**8. Check what others get.** Download all four files again and compare them with `SHA256SUMS.txt`.

## If something is wrong afterwards

Never replace a published file. Write the problem at the top of the release text. If the viewer has to go, its ZIP can be removed, and Qt's source stays as long as the viewer is offered. A corrected version gets a new number: the next candidate before the stable release, `v1.0.1` after it. A published tag is not moved.
