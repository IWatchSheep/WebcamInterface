# Claude Code as an independent tester

Do part A of `TESTING_GUIDE.md` first. Claude Code itself does not install Visual Studio, but part A should show the PC as it was.

"Independent" means: this Claude checks the finished packages and reports what it sees. It does not repair the software, and it does not get the opinions of the main PC. Repairs happen only on the main PC.

## Install

You need a paid Claude plan or a Console account. Administrator rights and Git are not needed. In PowerShell:

```powershell
irm https://claude.ai/install.ps1 | iex
```

It shows no progress while it downloads. Open a new terminal, then check:

```powershell
claude --version
claude doctor
```

The commands come from Anthropic's [setup page](https://code.claude.com/docs/en/setup), read on 2026-12-30. Look there if they have changed.

## Start

```powershell
cd C:\WebcamTest\WebcamInterface-TestKit-1.0.0-win64
claude --permission-mode default
```

Sign in through the browser when asked, and trust the folder. In this mode Claude asks before it runs commands or changes files. Read each question, and do not choose "don't ask again" for camera commands.

The kit holds two files for it:

- `CLAUDE.md`: its job and its rules.
- `.claude\settings.json`: refuses or asks for some commands. This is a second fence and not a guarantee. Your answer to each question is what counts.

## First message

Copy this:

> You are the independent tester for this kit. Read CLAUDE.md, TESTING_GUIDE.md and HARDWARE_CHECKLIST.md. Then read everything in the results folder. Tell me which tests are done, which are missing, and whether any number misses its limit. Do not start a camera and do not install anything.

## Who does what

| You | Claude Code |
|---|---|
| Start every camera test with `camera_test.ps1` | Tells you the next command and reads the result |
| Unplug, change the light, look at the picture | Compares the numbers with the limits |
| Decide about installing programs | Writes `results\REPORT.md` |

Claude Code sends your messages and the text it reads to Anthropic. The result files hold no pictures, user name or PC name.

Take `results` and the checklist back to the main PC when you are done. Do not connect this PC to GitHub for the tests.
