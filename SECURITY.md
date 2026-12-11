# Security policy

## Reporting a vulnerability

Please do not open a public issue for security problems. Use GitHub's private
reporting: the **Security** tab of this repository, then **Report a
vulnerability**. Include what you found, how to reproduce it and the version
or commit.

You can expect an acknowledgement within a few days. GoBlocks is a
volunteer project, so fixes are made as time allows; we will tell you when it
is fixed and credit you if you wish.

## Scope

GoBlocks is an offline editor and engine. Things we care about include memory
safety bugs in file loaders (native and imported formats), Luau sandbox
escapes, and the plugin and script APIs reaching the file system or network
beyond what is documented.

Only the latest `main` and the latest release are supported.
