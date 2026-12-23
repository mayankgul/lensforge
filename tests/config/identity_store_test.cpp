#include "lensforge/config/atomic_file.hpp"
#include "lensforge/config/identity_store.hpp"
#include "lensforge/core/uuid.hpp"

#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <catch2/catch_test_macros.hpp>

namespace {

class TemporaryDirectory final {
public:
  TemporaryDirectory() {
    std::random_device random;

    for (int attempt = 0; attempt < 32; ++attempt) {
      auto candidate = std::filesystem::temp_directory_path() /
                       ("lensforge-identity-" + std::to_string(random()) + "-" +
                        std::to_string(random()));

      if (std::filesystem::create_directory(candidate)) {
        path_ = std::filesystem::absolute(candidate);
        return;
      }
    }

    throw std::runtime_error("Unable to create temporary directory");
  }

  ~TemporaryDirectory() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }

  // delete copy constructor and copy assignment operator
  TemporaryDirectory(const TemporaryDirectory &) = delete;
  TemporaryDirectory &operator=(const TemporaryDirectory &) = delete;

  // delete move constructor and move assignment operator
  TemporaryDirectory(const TemporaryDirectory &&) = delete;
  TemporaryDirectory &operator=(const TemporaryDirectory &&) = delete;

  [[nodiscard]] const std::filesystem::path &path() const noexcept {
    return path_;
  }

private:
  std::filesystem::path path_;
};

template <typename T>
void require_success(const lensforge::core::Result<T> &result) {
  INFO((result ? "Success" : result.error().message));
  REQUIRE(result.has_value());
}

std::string read_document(const std::filesystem::path &path) {
  std::ifstream input{path, std::ios::binary};

  REQUIRE(input.is_open());

  return std::string{std::istreambuf_iterator<char>{input},
                     std::istreambuf_iterator<char>{}};
}

} // namespace

TEST_CASE("Atomic creation preserves existing files",
          "[config][identity][storage]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "identity";

  const auto first = lensforge::config::atomic_create_file(path, "original");

  require_success(first);

  CHECK(first->outcome == lensforge::config::AtomicCreateOutcome::Created);

  const auto second =
      lensforge::config::atomic_create_file(path, "replacement");

  require_success(second);

  CHECK(second->outcome ==
        lensforge::config::AtomicCreateOutcome::AlreadyExists);
  CHECK(read_document(path) == "original");
  CHECK(std::distance(std::filesystem::directory_iterator{directory.path()},
                      std::filesystem::directory_iterator{}) == 1);
}

TEST_CASE("Device identity is created on first startup", "[config][identity]") {
  const TemporaryDirectory directory;

  const auto state = directory.path() / "state";

  const auto result =
      lensforge::config::load_or_create_identity(state, "0.1.0");

  require_success(result);

  CHECK(result->created);
  CHECK(lensforge::core::is_uuid_v4(result->identity.device_id));
  CHECK(result->identity.manufacturer == "LensForge");
  CHECK(result->identity.model == "Virtual Camera");
  CHECK(result->identity.firmware_version == "0.1.0");
  CHECK(result->identity.serial_number == result->identity.device_id);
  CHECK(result->identity.hardware_id == "virtual-camera");
  CHECK(read_document(state / "identity.uuid") ==
        result->identity.device_id + "\n");
  CHECK((std::filesystem::status(state).permissions() &
         std::filesystem::perms::mask) == std::filesystem::perms::owner_all);
  CHECK((std::filesystem::status(state / "identity.uuid").permissions() &
         std::filesystem::perms::mask) ==
        (std::filesystem::perms::owner_read |
         std::filesystem::perms::owner_write));
}

TEST_CASE("Device identity survives subsequent initialization",
          "[config][identity]") {
  const TemporaryDirectory directory;

  const auto state = directory.path() / "state";

  const auto first = lensforge::config::load_or_create_identity(state, "0.1.0");

  require_success(first);

  const auto second =
      lensforge::config::load_or_create_identity(state, "0.2.0");

  require_success(second);

  CHECK(first->created);
  CHECK_FALSE(second->created);
  CHECK(first->identity.device_id == second->identity.device_id);
  CHECK(first->identity.serial_number == second->identity.serial_number);
  CHECK(second->identity.firmware_version == "0.2.0");
}

TEST_CASE("Independent state directories have independent identities",
          "[config][identity]") {
  const TemporaryDirectory directory;

  const auto first = lensforge::config::load_or_create_identity(
      directory.path() / "first", "0.1.0");

  const auto second = lensforge::config::load_or_create_identity(
      directory.path() / "second", "0.1.0");

  require_success(first);
  require_success(second);

  CHECK(first->identity.device_id != second->identity.device_id);
}

TEST_CASE("Corrupted device identity is not regenerated",
          "[config][identity]") {
  const TemporaryDirectory directory;

  const auto state = directory.path() / "state";

  require_success(lensforge::config::load_or_create_identity(state, "0.1.0"));

  const auto path = state / "identity.uuid";

  std::string contents;

  SECTION("Empty document") { contents = ""; }
  SECTION("Malformed UUID") { contents = "invalid-uuid\n"; }
  SECTION("Oversized document") { contents = std::string(1024, 'x'); }
  SECTION("Missing newline") {
    contents = "550e8400-e29b-41d4-a716-446655440000";
  }

  require_success(lensforge::config::atomic_replace_file(path, contents));

  const auto result =
      lensforge::config::load_or_create_identity(state, "0.1.0");

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
  CHECK(read_document(path) == contents);
}

TEST_CASE("Device identity rejects insecure state permissions",
          "[config][identity]") {
  const TemporaryDirectory directory;

  const auto state = directory.path() / "state";

  require_success(lensforge::config::load_or_create_identity(state, "0.1.0"));

  SECTION("Public state directory") {
    std::filesystem::permissions(state, std::filesystem::perms::group_read,
                                 std::filesystem::perm_options::add);
  }

  SECTION("Public identity file") {
    std::filesystem::permissions(state / "identity.uuid",
                                 std::filesystem::perms::others_read,
                                 std::filesystem::perm_options::add);
  }

  const auto result =
      lensforge::config::load_or_create_identity(state, "0.1.0");

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("Device identity rejects symbolic links", "[config][identity]") {
  const TemporaryDirectory directory;

  const auto state = directory.path() / "state";

  require_success(lensforge::config::load_or_create_identity(state, "0.1.0"));

  const auto target = directory.path() / "target";

  std::filesystem::path requested_state = state;

  SECTION("Symbolic link identity file") {
    const auto path = state / "identity.uuid";

    std::filesystem::rename(path, target);

    std::filesystem::create_symlink(target, path);
  }

  SECTION("Symbolic link state directory") {
    requested_state = target;

    std::filesystem::create_directory_symlink(state, target);
  }

  const auto result =
      lensforge::config::load_or_create_identity(requested_state, "0.1.0");

  CHECK_FALSE(result.has_value());
}

TEST_CASE("Concurrent identity initialization selects one UUID",
          "[config][identity]") {
  const TemporaryDirectory directory;

  const auto state = directory.path() / "state";

  std::promise<void> start;

  const auto gate = start.get_future().share();

  using Result = lensforge::core::Result<lensforge::config::IdentityLoadReport>;

  std::vector<std::future<Result>> workers;

  for (int index = 0; index < 8; ++index) {
    workers.push_back(std::async(std::launch::async, [state, gate]() {
      gate.wait();

      return lensforge::config::load_or_create_identity(state, "0.1.0");
    }));
  }

  start.set_value();

  std::string expected_uuid;

  int created_count{};

  for (auto &worker : workers) {
    const auto result = worker.get();

    require_success(result);

    if (expected_uuid.empty()) {
      expected_uuid = result->identity.device_id;
    }

    CHECK(result->identity.device_id == expected_uuid);

    if (result->created) {
      ++created_count;
    }
  }

  CHECK(created_count == 1);
  CHECK(read_document(state / "identity.uuid") == expected_uuid + "\n");
  CHECK(std::distance(std::filesystem::directory_iterator{state},
                      std::filesystem::directory_iterator{}) == 1);
}
