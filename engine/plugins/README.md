# engine/plugins

Hosts local Studio-style plugins: finding them in the plugins folder,
running them, and the Studio services they use.

- `plugin_host.*`: finds, loads, reloads and disables plugins. Start here.
- `plugin.*`: the `plugin` object and its toolbars, buttons and actions.
- `settings.*`: plugin settings and their JSON files.
- `selection.*`, `change_history.*`: the Selection service and a
  per-plugin view of the undo history.
- `luau/`: the Luau side, as its own library. `luau_runner.*` runs each
  plugin in its own VM; `plugin_api.cpp` and `services_api.cpp` are what
  scripts see.

Its interface is `plugin_host.hpp`, `plugin.hpp`, `plugin_mouse.hpp`,
`selection.hpp`, `change_history.hpp`, `settings.hpp` and
`luau/luau_runner.hpp`: the only headers other modules may
include (the `public` line in `modules.txt`). Everything else here is
private and can change freely.

Nothing here draws UI or touches the network. The editor reads
`PluginHost::plugins()` to draw toolbars and calls `press()` and
`trigger()`. See the Plugins section of ARCHITECTURE.md.
