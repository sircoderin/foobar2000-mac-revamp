# SDK and Version Configuration for foobar2000 macOS Extensions
#
# This file provides centralized SDK path and version configuration.
# The SDK is not in the repository: Scripts/ci/setup_sdk.sh downloads and builds it,
# and components/<name>/Scripts/build.sh runs that on the first build.
#
# Usage in generate_xcode_project.rb:
#   require_relative '../../../shared/sdk_config'
#   SDK_PATH = Fb2kSdk.path
#   VERSION = Fb2kVersions.get("foo_player_bar")  # Returns "1.0.0"
#
# Configure SDK via environment variable:
#   export FB2K_SDK_PATH="/path/to/SDK-2025-03-07"
#
# Or use the default relative path from extension directories.
#
# IMPORTANT: Versions are defined in shared/version.h - that is the source of truth.

module Fb2kSdk
  # Default SDK version (relative to project root)
  DEFAULT_SDK_DIR = "SDK-2025-03-07"

  def self.path
    # Check environment variable first
    if ENV['FB2K_SDK_PATH'] && !ENV['FB2K_SDK_PATH'].empty?
      return ENV['FB2K_SDK_PATH']
    end

    # Default: relative path from extension directory to project root
    # Components are at: PROJECT_ROOT/components/foo_*/
    # So ../../ gets us to PROJECT_ROOT
    "../../#{DEFAULT_SDK_DIR}"
  end
end

# Version configuration - reads from shared/version.h
module Fb2kVersions
  # Map component file names to their version constant names
  VERSION_MAP = {
    "foo_library_shell" => "LIBRARY_SHELL_VERSION",
    "foo_player_bar" => "PLAYER_BAR_VERSION",
    "foo_album_grid" => "ALBUM_GRID_VERSION",
    "foo_vis_milkdrop" => "MILKDROP_VISUALIZER_VERSION",
    "foo_bandcamp" => "BANDCAMP_VERSION"
  }

  # Parse version.h and extract versions
  def self.parse_version_file
    version_file = File.join(File.dirname(__FILE__), "version.h")
    unless File.exist?(version_file)
      puts "ERROR: shared/version.h not found at: #{version_file}"
      exit 1
    end

    versions = {}
    File.readlines(version_file).each do |line|
      # Match: #define PLAYER_BAR_VERSION "1.0.0"
      if line =~ /#define\s+(\w+_VERSION)\s+"([^"]+)"/
        versions[$1] = $2
      end
    end
    versions
  end

  # Get version for a component
  # Usage: Fb2kVersions.get("foo_player_bar") => "1.0.0"
  def self.get(component)
    const_name = VERSION_MAP[component.downcase]
    unless const_name
      puts "ERROR: Unknown component '#{component}'"
      puts "Valid components: #{VERSION_MAP.keys.join(', ')}"
      exit 1
    end

    versions = parse_version_file
    version = versions[const_name]
    unless version
      puts "ERROR: Version constant #{const_name} not found in version.h"
      exit 1
    end

    version
  end

  # Build number from a "major.minor.patch" string: major*10000 + minor*100 + patch
  # "1.0.0" => 10000, "1.2.3" => 10203
  def self.build_number_for(version)
    major, minor, patch = version.split('.').map(&:to_i)
    major.to_i * 10000 + minor.to_i * 100 + patch.to_i
  end

  # Build number for a component (used for CURRENT_PROJECT_VERSION)
  def self.get_build_number(component)
    build_number_for(get(component))
  end
end
