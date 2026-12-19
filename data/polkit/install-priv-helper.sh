#!/bin/bash
# SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# One-time installation of the Software Center's scoped privileged helper
# and its polkit action. After this, source enable/disable uses a single
# polkit action with auth_admin_keep: one password, then a short grace
# window without prompts. Run with root (sudo) once:
#
#   sudo ./install-priv-helper.sh
#
# (Or run it plain — polkit will prompt once: ./install-priv-helper.sh)
set -euo pipefail
cd "$(dirname "$0")"

install -D -m 0755 softwarecenter-priv /usr/libexec/softwarecenter-priv
install -D -m 0644 org.kde.bigscreen.softwarecenter.policy \
    /usr/share/polkit-1/actions/org.kde.bigscreen.softwarecenter.policy
echo "softwarecenter-priv installed: source enable/disable is password-cached (auth_admin_keep)"
