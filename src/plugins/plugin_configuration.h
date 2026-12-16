// SPDX-FileCopyrightText: © 2021-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <memory>

#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_identity.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QString>

#include <boost/describe.hpp>
#include <nlohmann/json_fwd.hpp>

namespace zrythm::plugins
{

/**
 * @brief Configuration of a plugin in a project.
 *
 * An installed plugin has a descriptor (@ref descr_), which provides its
 * identity, name and category. A plugin that is not installed has no
 * descriptor: its configuration keeps the identity (@ref identity_) and the
 * name (@ref name_) saved with the project.
 */
class PluginConfiguration : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    zrythm::plugins::PluginDescriptor * descriptor READ descriptor CONSTANT)
  Q_PROPERTY (QString name READ name CONSTANT FINAL)
  Q_PROPERTY (QString category READ category CONSTANT FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  PluginConfiguration (QObject * parent = nullptr) : QObject (parent) { };

  // ============================================================================
  // QML Interface
  // ============================================================================

  PluginDescriptor * descriptor () const { return descr_.get (); }

  /**
   * @brief Display name of the plugin.
   *
   * Comes from the installed descriptor when available, otherwise from the
   * name saved with the project.
   */
  [[nodiscard]] QString name () const { return get_name ().to_qstring (); }

  /**
   * @brief Category of the installed plugin, or an empty string when the
   * plugin is not installed.
   */
  [[nodiscard]] QString category () const
  {
    return descr_ != nullptr ? descr_->category () : QString{};
  }

  // ============================================================================

  /**
   * @brief Creates a configuration for the given descriptor of an installed
   * plugin.
   *
   * @return A configuration that holds a copy of the descriptor, the plugin's
   * identity and its name, with the generic UI forced when the descriptor
   * has no custom UI.
   */
  static std::unique_ptr<PluginConfiguration>
  create_new_for_descriptor (const zrythm::plugins::PluginDescriptor &descr);

  enum class HostingType : std::uint8_t
  {
    /**
     * @brief Plugin hosted via JUCE.
     */
    JUCE,

    /**
     * @brief Plugin hosted via custom plugin format implementation.
     *
     * @note Unimplemented.
     */
    Custom
  };

public:
  /**
   * @brief Forces the generic UI when the descriptor has no custom UI.
   *
   * A configuration without a descriptor is left unchanged.
   */
  void validate ();

  friend void init_from (
    PluginConfiguration       &obj,
    const PluginConfiguration &other,
    utils::ObjectCloneType     clone_type);

  zrythm::plugins::PluginDescriptor * get_descriptor () const
  {
    return descr_.get ();
  }

  /**
   * @brief Returns the display name of the plugin.
   *
   * Comes from the installed descriptor when available, otherwise from the
   * name saved with the project.
   */
  [[nodiscard]] utils::Utf8String get_name () const
  {
    return descr_ != nullptr ? descr_->name_ : name_;
  }

  /**
   * @brief Returns the identity of the plugin.
   *
   * Comes from the installed descriptor when available, otherwise from the
   * identity saved with the project.
   */
  [[nodiscard]] PluginIdentity identity () const
  {
    return descr_ != nullptr ? descr_->identity () : identity_;
  }

  void copy_fields_from (const PluginConfiguration &other);

private:
  static constexpr auto kIdentityKey = "identity"sv;
  static constexpr auto kNameKey = "name"sv;
  static constexpr auto kForceGenericUIKey = "forceGenericUI"sv;
  friend void to_json (nlohmann::json &j, const PluginConfiguration &p);
  friend void from_json (const nlohmann::json &j, PluginConfiguration &p);

public:
  /** The descriptor of the installed plugin, or null when the plugin is not
   * installed. */
  std::unique_ptr<zrythm::plugins::PluginDescriptor> descr_;

  /** Identity saved with the project. Used when @ref descr_ is null. */
  PluginIdentity identity_;

  /** Display name saved with the project. Used when @ref descr_ is null. */
  utils::Utf8String name_;

  HostingType hosting_type_{ HostingType::JUCE };

  /** Whether to force a generic UI. */
  bool force_generic_ui_{};

  BOOST_DESCRIBE_CLASS (
    PluginConfiguration,
    (),
    (descr_, identity_, name_, hosting_type_, force_generic_ui_),
    (),
    ())
};

}
