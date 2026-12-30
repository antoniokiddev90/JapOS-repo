Git 2.56.1 for JapOS

Git by Linus Torvalds and the Git contributors, under the GNU
General Public License version 2 (some parts LGPL-2.1). The
complete license texts are installed in
/usr/share/licenses/git/ and the complete upstream source is in
the package source tree. This package depends on the zlib
package.

Installed files:
  /usr/bin/git                    Git
  /usr/bin/git-upload-pack        dashed-command launchers
  /usr/bin/git-receive-pack       (tiny programs that exec
  /usr/bin/git-upload-archive      /usr/bin/git under the
  /usr/bin/git-shell               dashed name, for local and
  /usr/bin/git-daemon              ssh transports)
  /usr/share/git/templates/       git init templates

Try:
  git --version
  git init demo
  cd demo
  git config user.name "Your Name"
  git config user.email "you@example.com"
  echo hello > hello.txt
  git add hello.txt
  git commit -m "first commit"
  git log --oneline

Recommended configuration: there is no less or vi in JapOS, so
set GIT_PAGER=cat and EDITOR=edit (or git config core.pager cat
and core.editor edit).

Limitations, honestly: no HTTPS transport (no libcurl/OpenSSL),
no gettext translations, no iconv encoding conversion, no
Perl/Python helper scripts (git add --interactive, git send-email,
git svn), no threads (index-pack and grep are single-threaded),
no fsmonitor, and no Rust components (NO_RUST). Local operations
and the git:// and ssh transports (with the ssh package
installed) are included. File timestamps have one-second
resolution.
