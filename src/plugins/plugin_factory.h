// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <utility>

#include "plugins/plugin_all.h"
#include "utils/registry_utils.h"

#include <type_safe/optional_ref.hpp>

namespace zrythm::plugins
{

namespace discovery
{
class PluginCatalog;
}

/**
 * @brief Factory for plugins.
 *
 * @note API that starts with `add` adds the object to the project and should be
 * used in most cases. API that starts with `create` only creates and registers
 * the object but does not add it to the project (this should only be used
 * internally).
 */
class PluginFactory : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  using PluginConfiguration = zrythm::plugins::PluginConfiguration;

  // A handler that will be called on the main thread either asynchronously or
  // synchronously (depending on the plugin format) when the plugin has finished
  // instantiation
  using InstantiationFinishedHandler =
    std::function<void (plugins::PluginUuidReference, bool, const QString &)>;

  struct InstantiationFinishOptions
  {
    InstantiationFinishedHandler handler_;

    /**
     * Context object for the handler connection (the handler is invoked on
     * this object's thread, and the connection is removed when it is
     * destroyed). May be nullptr, in which case the plugin itself is used.
     */
    QObject * handler_context_{};
  };

  struct CommonFactoryDependencies
  {
    utils::IObjectRegistry   &registry;
    discovery::PluginCatalog &plugin_catalog;
    plugins::JucePlugin::CreatePluginInstanceAsyncFunc
                                           create_plugin_instance_async_func_;
    std::function<units::sample_rate_t ()> sample_rate_provider_;
    std::function<units::sample_u32_t ()>  buffer_size_provider_;
    plugins::PluginHostWindowFactory       top_level_window_provider_;
    utils::MainThreadClosureDispatcher    &main_thread_dispatcher_;
    PluginHostMainThreadCallbacks          main_thread_callbacks_{};

    /**
     * @brief The shared lilv world used by LV2 plugins.
     *
     * May be null when no LV2 world was provided; constructing an LV2
     * plugin then throws std::logic_error.
     */
    std::shared_ptr<plugins::Lv2World> lv2_world_ = nullptr;
  };

  PluginFactory () = delete;
  PluginFactory (
    CommonFactoryDependencies dependencies,
    QObject *                 parent = nullptr)
      : QObject (parent), dependencies_ (std::move (dependencies))
  {
  }

private:
  template <typename PluginT> class Builder
  {
    friend class PluginFactory;

  private:
    explicit Builder (CommonFactoryDependencies dependencies)
        : dependencies_ (std::move (dependencies))
    {
    }

    Builder &with_setting (const PluginConfiguration &setting)
    {
      setting_ = type_safe::opt_ref (setting);
      return *this;
    }

    Builder &with_instantiation_finished_options (
      InstantiationFinishOptions instantiation_finish_options)
    {
      instantiation_finish_options_.emplace (instantiation_finish_options);
      return *this;
    }

  public:
    auto build ()
    {
      auto obj_ref = [&] () {
        if constexpr (
          std::is_same_v<PluginT, plugins::ClapPlugin>
          || std::is_same_v<PluginT, plugins::Vst3Plugin>)
          {
            return utils::create_object<PluginT> (
              dependencies_.registry, dependencies_.registry,
              dependencies_.top_level_window_provider_);
          }
        else if constexpr (std::is_same_v<PluginT, plugins::Lv2Plugin>)
          {
            // Lv2Plugin's constructor throws on a null world
            return utils::create_object<PluginT> (
              dependencies_.registry, dependencies_.registry,
              dependencies_.lv2_world_, dependencies_.sample_rate_provider_,
              dependencies_.buffer_size_provider_,
              dependencies_.top_level_window_provider_);
          }
        else if constexpr (
          std::derived_from<PluginT, plugins::InternalPluginBase>)
          {
            return utils::create_object<PluginT> (
              dependencies_.registry, dependencies_.registry);
          }
        else
          {
            return utils::create_object<PluginT> (
              dependencies_.registry, dependencies_.registry,
              dependencies_.create_plugin_instance_async_func_,
              dependencies_.sample_rate_provider_,
              dependencies_.buffer_size_provider_);
          }
      }();

      obj_ref.template get_object_as<PluginT> ()->set_plugin_catalog (
        dependencies_.plugin_catalog);
      obj_ref.template get_object_as<PluginT> ()->set_main_thread_services (
        dependencies_.main_thread_dispatcher_,
        dependencies_.main_thread_callbacks_);

      if (instantiation_finish_options_.has_value ())
        {
          // set instantiation finished handler and apply configuration, which
          // will either fire the instantiation finished handler immediately or
          // later (depending on the plugin format)
          const auto instantiation_finish_opts =
            instantiation_finish_options_.value ();
          auto * plugin = obj_ref.get ();
          QObject::connect (
            plugin, &zrythm::plugins::Plugin::instantiationFinished,
            instantiation_finish_opts.handler_context_ != nullptr
              ? instantiation_finish_opts.handler_context_
              : plugin,
            [obj_ref,
             instantiation_finish_opts] (bool successful, const QString &error) {
              instantiation_finish_opts.handler_ (obj_ref, successful, error);
            },
            Qt::SingleShotConnection);
        }

      if (setting_.has_value ())
        {
          obj_ref.template get_object_as<PluginT> ()->set_configuration (
            setting_.value ());
        }
      else
        {
          throw std::logic_error ("PluginConfiguration required");
        }

      return obj_ref;
    }

  private:
    CommonFactoryDependencies                          dependencies_;
    type_safe::optional_ref<const PluginConfiguration> setting_;
    std::optional<InstantiationFinishOptions> instantiation_finish_options_;
  };

  template <typename PluginT> auto get_builder () const
  {
    auto builder = Builder<PluginT> (dependencies_);
    return builder;
  }

public:
  template <typename PluginT>
  std::unique_ptr<PluginT> build_for_deserialization () const
  {
    auto obj = [&] () -> std::unique_ptr<PluginT> {
      if constexpr (
        std::is_same_v<PluginT, plugins::ClapPlugin>
        || std::is_same_v<PluginT, plugins::Vst3Plugin>)
        {
          return std::make_unique<PluginT> (
            dependencies_.registry, dependencies_.top_level_window_provider_);
        }
      else if constexpr (std::is_same_v<PluginT, plugins::Lv2Plugin>)
        {
          // Lv2Plugin's constructor throws on a null world
          return std::make_unique<PluginT> (
            dependencies_.registry, dependencies_.lv2_world_,
            dependencies_.sample_rate_provider_,
            dependencies_.buffer_size_provider_,
            dependencies_.top_level_window_provider_);
        }
      else if constexpr (std::derived_from<PluginT, plugins::InternalPluginBase>)
        {
          return std::make_unique<PluginT> (dependencies_.registry);
        }
      else
        {
          return std::make_unique<PluginT> (
            dependencies_.registry,
            dependencies_.create_plugin_instance_async_func_,
            dependencies_.sample_rate_provider_,
            dependencies_.buffer_size_provider_);
        }
    }();
    obj->set_plugin_catalog (dependencies_.plugin_catalog);
    obj->set_main_thread_services (
      dependencies_.main_thread_dispatcher_,
      dependencies_.main_thread_callbacks_);
    return obj;
  }

public:
  plugins::PluginUuidReference create_plugin_from_setting (
    const PluginConfiguration &setting,
    InstantiationFinishOptions instantiation_finish_options) const
  {
    const auto * descriptor = setting.descriptor ();
    if (descriptor == nullptr)
      {
        throw std::invalid_argument ("Setting with valid descriptor required");
      }

    const auto protocol = descriptor->protocol_;
    if (protocol == plugins::Protocol::ProtocolType::CLAP)
      {
        return get_builder<plugins::ClapPlugin> ()
          .with_setting (setting)
          .with_instantiation_finished_options (instantiation_finish_options)
          .build ();
      }
    if (protocol == plugins::Protocol::ProtocolType::VST3)
      {
        return get_builder<plugins::Vst3Plugin> ()
          .with_setting (setting)
          .with_instantiation_finished_options (instantiation_finish_options)
          .build ();
      }
    if (protocol == plugins::Protocol::ProtocolType::LV2)
      {
        return get_builder<plugins::Lv2Plugin> ()
          .with_setting (setting)
          .with_instantiation_finished_options (instantiation_finish_options)
          .build ();
      }
    if (protocol == plugins::Protocol::ProtocolType::Internal)
      {
        if (modulators::Modulator::descriptor_is_native_modulator (*descriptor))
          {
            return get_builder<modulators::Modulator> ()
              .with_setting (setting)
              .with_instantiation_finished_options (instantiation_finish_options)
              .build ();
          }

        return get_builder<plugins::FaustPlugin> ()
          .with_setting (setting)
          .with_instantiation_finished_options (instantiation_finish_options)
          .build ();
      }

    return get_builder<plugins::JucePlugin> ()
      .with_setting (setting)
      .with_instantiation_finished_options (instantiation_finish_options)
      .build ();
  }

// TODO
#if 0
  template <typename PluginT>
  auto clone_new_object_identity (const PluginT &other) const
  {
    return plugin_registry_.clone_object (other, plugin_registry_);
  }

  template <typename PluginT>
  auto clone_object_snapshot (const PluginT &other, QObject &owner) const
  {
    PluginT * new_obj{};

    new_obj = utils::clone_qobject (
      other, &owner, utils::ObjectCloneType::Snapshot, plugin_registry_);
    return new_obj;
  }
#endif

private:
  CommonFactoryDependencies dependencies_;
};
}
