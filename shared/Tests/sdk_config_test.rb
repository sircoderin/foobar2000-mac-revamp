# Plain-Ruby tests for shared/sdk_config.rb (no gems). Run via shared/scripts/run_tests.sh.
require_relative '../sdk_config'

def check(cond, msg)
  raise "FAIL: #{msg}" unless cond
end

check(Fb2kVersions.build_number_for("1.0.0") == 10000, "1.0.0 => 10000")
check(Fb2kVersions.build_number_for("0.1.0") == 100, "0.1.0 => 100")
check(Fb2kVersions.build_number_for("1.2.3") == 10203, "1.2.3 => 10203")
check(Fb2kVersions.build_number_for("2.0.0") > Fb2kVersions.build_number_for("1.99.99"),
      "2.0.0 > 1.99.99")

%w[foo_library_shell foo_player_bar foo_album_grid foo_vis_milkdrop foo_bandcamp].each do |name|
  check(Fb2kVersions.get(name) == "1.0.0", "#{name} version is 1.0.0")
  check(Fb2kVersions.get_build_number(name) == 10000, "#{name} build number is 10000")
end

puts "sdk_config_test: all passed"
