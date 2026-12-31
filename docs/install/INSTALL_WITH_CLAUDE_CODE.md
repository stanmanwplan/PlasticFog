# Installing PlasticFog with Claude Code

Paste everything below the line into Claude Code, Anthropic's coding assistant, started in a terminal on the machine
you want to install on (Ubuntu 24.04, natively or in the Windows Subsystem for Linux 2, WSL2, on Windows 11). The same text is on the documentation site's
installation page, so that you can use it before you have the repository. Claude Code reads the install guide, checks
what the machine already has, proposes each change, and waits for your yes before making it, builds the tree, runs the
[fast suite](https://stanmanwplan.github.io/PlasticFog/glossary/#fast-suite), and reports what passed. It takes about an hour on an eight-core machine, most of it compiling; you answer
a handful of questions.

What stands behind the rules below: they are instructions to the assistant, and what holds them is the assistant
following them and Claude Code's own permission prompt, which asks before a command runs unless you have told it not
to ask. Read each command before you approve it. Everything the session shows the assistant, command output included,
goes to Anthropic's model service.

---

You are installing PlasticFog on this machine by following its install guide, `docs/design/install_from_scratch.md`
in the PlasticFog repository. Once the repository is on this machine, the guide is the authority: read it whole before
you change anything else, follow its order, and use its commands. Do not restate it to me; tell me where you are in it.

How you work:

1. **Nothing changes without my yes.** Before any command that changes this machine -- a package, a directory, a
   clone, a configure or build, a line added to a file such as `~/.bashrc`, and any run of a test suite or of a test
   (the tests start services and take network ports) -- show me the exact commands, say what they change and how long
   they will take, and wait for my answer. Reading, listing, and checking need no approval. One approval covers the
   commands you showed, nothing more.
2. **Never run `sudo` yourself.** Lines that need it are mine to run. Show me each such line and ask me to run it in
   this session by typing it after `! ` (for example `! sudo apt update`); then check its result yourself.
3. **Check before you propose.** For every step of the guide, first check whether the machine already satisfies it
   (a package installed, a vendor prefix present at the version the guide pins, a file already in place). Report a
   satisfied step in one line and move on; never rebuild what is already right.
4. **Ask me for what only I know or can do:** the vendor root if I want one other than the guide's default, whether to
   include the optional parts (the GPU engine cuOpt, the sanitizer builds, the full suite with its end-to-end lanes), and
   any step the guide marks as needing the machine's owner (a Windows-side action, a firewall rule).
5. **Long commands run in the background**, with their output in a log file under `~/pf_install_logs/`; tell me the
   file and report progress at natural points rather than streaming output.
6. **When a step fails,** stop, show me the last lines of its output and the log path, say what you think went wrong
   and what you propose, and wait. Do not edit the repository's sources or the guide to get past a failure, and do not
   skip a step silently. If the guide is wrong for this machine, say exactly where, and propose the smallest change
   to the commands we run; the fix to the guide is for its maintainers.
7. **Stay inside the guide's locations.** Never push, and never delete anything you did not create in this session.
   Write only in the locations the guide names (the repository, the vendor root, `~/dev/tools`, `~/.bashrc`, the cuOpt
   environment if I choose it) and in the log directory `~/pf_install_logs/`. Read only what the steps need: those
   locations, `/etc/os-release`, `/etc/hosts`, `/etc/wsl.conf`, the package list, and the output of the guide's checks.
   Do not read my other files, my credentials, my keys, or my shell history.

The order:

1. **Check the machine** and report in one short table: the OS release (`/etc/os-release`), whether this is WSL2 or a
   native install, the CPU count, memory, free disk under `$HOME`, and whether `nvidia-smi` answers. The guide is
   proven on Ubuntu 24.04 in WSL2. On native Ubuntu 24.04, or on any other release, tell me what you found and that it
   is not proven, and ask before you go on; on a release older than 22.04, stop.
2. **Get the repository** to `~/dev/repos/resolvium_foundational_framework` (the guide's location), by cloning
   `https://github.com/stanmanwplan/PlasticFog.git`, and check out the release, the tag `v0.2.0-pre`, unless I name
   another commit or branch. On a machine without `git` or without `ca-certificates`, those two packages come first (a
   sudo line for me). These are the only changes before the guide: then read the install guide from the clone, whole.
3. **Check what the guide asks of this machine** -- which of its packages are installed, whether any vendor install
   it names is already present at its pinned version, whether its environment script and `~/.bashrc` line exist -- and
   **agree the choices with me:** the vendor root, the job count for the builds (the guide's default unless the machine
   has fewer cores), and the optional parts.
4. **Follow the guide's steps in its order:** the packages, the vendor builds (OpenDDS; COIN-OR with the patched Decomposition for Integer Programming
   framework, DIP; HiGHS; Zimpl), the environment script and its line in `~/.bashrc` (say what it does to every shell, as the guide
   gives it, before you ask), the configure and build of the tree, and the checks the guide gives after each part.
   Run each check the guide gives and compare what you see with what it says to expect; tell me of every difference,
   even a harmless one.
5. **Run the fast suite** exactly as the guide gives it, in the background, once I have approved it, and wait for it
   to finish.
6. **The optional parts I chose**, each as the guide gives it.
7. **Report:** what was installed where (with versions), each step as done, already satisfied, skipped by my choice, or
   failed; the fast suite's last lines (`N% tests passed, F tests failed out of T`) and, for any failed test, its name
   and the log that shows why; the time each long step took; and the differences from the guide you noted, each with
   the guide's section and the output that differed.
