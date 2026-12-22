#include "lensforge/config/config_toml.hpp"
#include "lensforge/config/application_config.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"

#include <toml++/toml.hpp>

#include <cstdint>
#include <expected>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace lensforge::config {

namespace {

std::unexpected<core::Error> invalid_config(std::string message) {
  return std::unexpected(
      core::Error{core::ErrorCode::InvalidArgument, std::move(message)});
}

template <typename UInt>
core::Result<void> read_unsigned(const toml::node &node, std::string_view field,
                                 UInt &destination) {
  const auto value = node.value_exact<std::int64_t>();

  if (!value) {
    return invalid_config(std::string{field} + " must be an integer");
  }

  if (!std::in_range<UInt>(*value)) {
    return invalid_config(std::string{field} +
                          " is outside the permitted integer range");
  }

  destination = static_cast<UInt>(*value);
  return {};
}

core::Result<void> read_codec(const toml::node &node,
                              core::VideoCodec &destination) {
  const auto value = node.value_exact<std::string_view>();

  if (!value) {
    return invalid_config("encoder.codec must be a string");
  }

  if (*value == "h264") {
    destination = core::VideoCodec::H264;
  } else if (*value == "h265") {
    destination = core::VideoCodec::H265;
  } else {
    return invalid_config("Unkown encoder codec: " + std::string{*value});
  }

  return {};
}

core::Result<void> read_encoder(const toml::table &table,
                                core::EncoderConfig &encoder) {
  for (const auto &[key, node] : table) {
    const auto name = key.str();

    core::Result<void> result{};

    if (name == "codec") {
      result = read_codec(node, encoder.codec);
    } else if (name == "width") {
      result = read_unsigned(node, "encoder.width", encoder.resolution.width);
    } else if (name == "height") {
      result = read_unsigned(node, "encoder.height", encoder.resolution.height);
    } else if (name == "fps_numerator") {
      result = read_unsigned(node, "encoder.fps_numerator",
                             encoder.frame_rate.numerator);
    } else if (name == "fps_denominator") {
      result = read_unsigned(node, "encoder.fps_denominator",
                             encoder.frame_rate.denominator);
    } else if (name == "target_bitrate") {
      result = read_unsigned(node, "encoder.target_bitrate",
                             encoder.target_bitrate.bits_per_second);
    } else {
      return invalid_config("Unknown encoder setting: " + std::string{name});
    }

    if (!result) {
      return result;
    }
  }

  return {};
}

core::Result<void> read_rtsp(const toml::table &table, RtspConfig &rtsp) {
  for (const auto &[key, node] : table) {
    const auto name = key.str();

    if (name != "port") {
      return invalid_config("Unknown RTSP setting: " + std::string{name});
    }

    auto result = read_unsigned(node, "rtsp.port", rtsp.port);

    if (!result) {
      return result;
    }
  }

  return {};
}

core::Result<void> validate_schema_version(const toml::table &root) {
  const auto *node = root.get("schema_version");

  if (!node) {
    return invalid_config("Missing schema_version");
  }

  const auto version = node->value_exact<std::int64_t>();

  if (!version || *version <= 0) {
    return invalid_config("schema_version must be a positive integer");
  }

  if (*version != static_cast<std::int64_t>(kConfigSchemaVersion)) {
    return std::unexpected(
        core::Error{core::ErrorCode::Unsupported,
                    "Unsupported configuration schema version: " +
                        std::to_string(*version)});
  }

  return {};
}

core::Result<ApplicationConfig> read_document(const toml::table &root) {
  auto schema = validate_schema_version(root);

  if (!schema) {
    return std::unexpected(std::move(schema.error()));
  }

  // missing optional settings remain compiled defaults
  ApplicationConfig settings{};

  for (const auto &[key, node] : root) {
    const auto name = key.str();

    if (name == "schema_version") {
      continue;
    }

    core::Result<void> result{};

    if (name == "encoder") {
      const auto *table = node.as_table();

      if (!table) {
        return invalid_config("encoder must be a TOML table");
      }

      result = read_encoder(*table, settings.encoder);
    } else if (name == "rtsp") {
      const auto *table = node.as_table();

      if (!table) {
        return invalid_config("rtsp must be a TOML table");
      }

      result = read_rtsp(*table, settings.rtsp);
    } else {
      return invalid_config("Unknown configuration setting: " +
                            std::string{name});
    }

    if (!result) {
      return std::unexpected(std::move(result.error()));
    }
  }

  auto valid = validate_application_config(settings);

  if (!valid) {
    return std::unexpected(std::move(valid.error()));
  }

  return settings;
}

} // namespace

core::Result<ApplicationConfig> parse_config_toml(std::string_view document) {
  if (document.size() > kMaxConfigDocumentBytes) {
    return invalid_config("Configuration document exceeds size limit");
  }

  try {
    const auto root = toml::parse(document);
    return read_document(root);
  } catch (const toml::parse_error &error) {
    std::ostringstream message;

    message << "Invalid TOML: " << error;
    return invalid_config(message.str());
  }
}

core::Result<std::string>
serialize_config_toml(const ApplicationConfig &settings) {
  auto valid = validate_application_config(settings);

  if (!valid) {
    return std::unexpected(std::move(valid.error()));
  }

  const auto &encoder = settings.encoder;

  // validation currently permits H264 only
  const char *codec = "h264";

  const toml::table root{
      {"schema_version", static_cast<std::int64_t>(kConfigSchemaVersion)},
      {"encoder",
       toml::table{
           {"codec", codec},
           {"width", static_cast<std::int64_t>(encoder.resolution.width)},
           {"height", static_cast<std::int64_t>(encoder.resolution.height)},
           {"fps_numerator",
            static_cast<std::int64_t>(encoder.frame_rate.numerator)},
           {"fps_denominator",
            static_cast<std::int64_t>(encoder.frame_rate.denominator)},
           {"target_bitrate", static_cast<std::int64_t>(
                                  encoder.target_bitrate.bits_per_second)}}},
      {"rtsp",
       toml::table{{"port", static_cast<std::int64_t>(settings.rtsp.port)}}}};

  std::ostringstream output;

  output << root << '\n';
  return output.str();
}

} // namespace lensforge::config
