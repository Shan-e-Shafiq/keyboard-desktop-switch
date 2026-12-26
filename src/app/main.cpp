// SPDX-License-Identifier: MIT
#include <windows.h>

#include <cstdio>
#include <exception>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/platform.h"
#include "common/cli.h"
#include "common/logging.h"
#include "desktop_switch/keymap.h"
#include "kds/build_info.h"

namespace {

std::string key_name(kds::VirtualKey key) {
    switch (key) {
        case kds::vk::kTab: return "Tab";
        case kds::vk::kLeft: return "Left Arrow";
        case kds::vk::kRight: return "Right Arrow";
        case kds::vk::kLWin: return "Left Win";
        case kds::vk::kF2: return "F2";
        case kds::vk::kLControl: return "Left Ctrl";
        case kds::vk::kRControl: return "Right Ctrl";
        case kds::vk::kLMenu: return "Left Alt";
        case kds::vk::kRMenu: return "Right Alt";
        default: break;
    }
    // A key added to the table without a name here is still shown.
    std::ostringstream out;
    out << "VK 0x" << std::hex << std::uppercase << static_cast<unsigned>(key);
    return out.str();
}

void print_mapping(const std::string& from, const kds::KeyCombo& to) {
    std::cout << "  " << std::left << std::setw(26) << from << "->";
    const char* separator = " ";
    for (const kds::VirtualKey key : to) {
        if (key != 0) {
            std::cout << separator << key_name(key);
            separator = " + ";
        }
    }
    std::cout << '\n';
}

int show_config() {
    const kds::RemapTable& table = kds::keymap();
    std::cout << "Compiled-in mappings (physical keys -> what Windows receives):\n\n";
    for (const kds::KeyRemap& remap : table.keys) {
        print_mapping(key_name(remap.from), remap.to);
    }
    for (const kds::ChordRemap& remap : table.chords) {
        print_mapping(key_name(remap.modifier) + " + " + key_name(remap.action), remap.to);
    }
    std::cout << "\nElevated agent (kElevatedAgent in include/desktop_switch/keymap.h): "
              << (kds::kElevatedAgent ? "yes" : "no")
              << "\n\nThere is no configuration file. To change a mapping, edit src/core/keymap.cpp, rebuild and "
                 "reinstall.\n";
    return 0;
}

int dispatch(const kds::CliOptions& options) {
    using kds::Command;
    switch (options.command) {
        case Command::Run: return kds::platform::run(options);
        case Command::Start: return kds::platform::start();
        case Command::Stop: return kds::platform::stop();
        case Command::Restart: return kds::platform::restart();
        case Command::Reload: return kds::platform::reload();
        case Command::Status: return kds::platform::status();
        case Command::Install: return kds::platform::install();
        case Command::Uninstall: return kds::platform::uninstall(options);
        case Command::Config: return show_config();
        case Command::Version:
            std::cout << kds::build::kProgramName << ' ' << kds::build::kVersion << '\n';
            return 0;
        case Command::Help:
            std::cout << kds::usage_text();
            return 0;
        case Command::WindowsService:
        case Command::WindowsAgent: return kds::platform::run_internal_command(options);
    }
    return 2;
}

int real_main(const std::vector<std::string>& arguments) {
    const std::vector<std::string_view> args(arguments.begin(), arguments.end());
    const kds::CliParseResult parsed = kds::parse_command_line(args);
    if (!parsed.options) {
        std::cerr << "error: " << parsed.error << "\n\nRun 'keyboard-desktop-switch help' for usage.\n";
        return 2;
    }
    kds::log::logger().use_stderr();
    return dispatch(*parsed.options);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        std::vector<std::string> arguments;
        for (int i = 1; i < argc; ++i) {
            const int size = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string arg(size > 0 ? static_cast<std::size_t>(size - 1) : 0, '\0');
            if (size > 1) {
                WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, arg.data(), size, nullptr, nullptr);
            }
            arguments.push_back(std::move(arg));
        }
        return real_main(arguments);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fatal: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "fatal: unexpected error\n");
    }
    return 1;
}
