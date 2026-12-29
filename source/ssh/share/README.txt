JapOS ssh 1.0.0
===============

SSH-2 client for JapOS, written from scratch on top of Mbed TLS 3.6.8
(used under the Apache License 2.0; see licenses/MbedTLS.txt). The client
itself is MIT licensed; see licenses/MIT.txt.

Usage
-----

    ssh [-v] [-t] [-T] [-p port] [-l user] [-i identity]
        [-F config] [-o option] [user@]host [command ...]
    ssh -V

With no command and a terminal on stdin, ssh requests a remote pty
(TERM and window size are sent, window changes are forwarded, the local
terminal is put in raw mode and restored on exit) and starts a shell.
Type ~. at the start of a line to disconnect. With a command, the remote
exit status becomes the ssh exit status. Connection and authentication
failures exit with status 255.

Algorithms
----------

Key exchange:      curve25519-sha256, ecdh-sha2-nistp256
Host key:          ecdsa-sha2-nistp256, ecdsa-sha2-nistp384,
                   ecdsa-sha2-nistp521, rsa-sha2-512, rsa-sha2-256
Cipher (AEAD):     aes256-gcm@openssh.com, aes128-gcm@openssh.com
MAC (negotiated,   hmac-sha2-256, hmac-sha2-512
unused with AEAD):
Compression:       none

Ed25519 host keys and identities are not supported because the vendored
Mbed TLS 3.6.8 build has no EdDSA. Servers that also offer an ECDSA or
RSA host key (the OpenSSH default) work unchanged. Rekeying is
supported in both directions; RekeyLimit defaults to 1G and can be set
as low as 1024 bytes, for example -o RekeyLimit=16384.

Authentication
--------------

Password and keyboard-interactive authentication prompt on the terminal
with echo disabled. Public key authentication supports unencrypted
OpenSSH-format and PEM/DER ECDSA (nistp256/384/521) and RSA identities,
plus passphrase-protected PEM/DER keys. Encrypted OpenSSH-format keys
(bcrypt KDF) are not supported. Default identities ~/.ssh/id_ecdsa and
~/.ssh/id_rsa are tried when present; -i adds an explicit identity.

Host keys
---------

The first connection to a host shows the SHA-256 fingerprint of the
host key and asks for confirmation (answer yes or paste the
fingerprint). Accepted keys are stored in ~/.ssh/known_hosts in the
standard format, with [host]:port for non-standard ports. A changed
host key is a hard error. For scripts and tests use
-o StrictHostKeyChecking=accept-new to record a new key without
prompting, or -o UserKnownHostsFile=/dev/null together with accept-new
to skip storage. StrictHostKeyChecking=yes refuses unknown hosts.

Configuration
-------------

~/.ssh/config is read first, then /etc/ssh/ssh.conf (installed from
this package). Host blocks with * and ? patterns and ! negation are
supported. Recognised keywords: HostName, Port, User, IdentityFile,
StrictHostKeyChecking, UserKnownHostsFile, ConnectTimeout, RekeyLimit,
BatchMode, PreferredAuthentications, KexAlgorithms,
HostKeyAlgorithms, Ciphers, ServerAliveInterval, RequestTTY and
NumberOfPasswordPrompts. Command line options and -o keyword=value
override config files.

Limits
------

IPv4 only. One session channel: no port forwarding, agent forwarding,
X11 forwarding, SFTP/SCP subsystem, multiplexing, certificates,
jump hosts or strict-kex extension. Password change requests from the
server are refused with an error.
