// SPDX-License-Identifier: MIT
//
// Operations behind the CLI commands, implemented in src/windows/platform.cpp.
#pragma once

#include <optional>

#include "common/cli.h"

namespace kds::platform {

// Runs the remapper in the foreground until stopped. Returns the process exit code.
int run(const CliOptions& options);

int install();
int uninstall(const CliOptions& options);
int start();
int stop();
int restart();
int reload();
int status();

// The windows-service and windows-agent entry points.
int run_internal_command(const CliOptions& options);

}  // namespace kds::platform
