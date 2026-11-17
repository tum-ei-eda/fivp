# Dependency sources

FIVP uses [Bender](https://github.com/pulp-platform/bender) 0.32.1 or newer to
fetch its runtime and RTL source dependencies. CMake configures and builds them.
The shared runtime uses [Bender.yml](../Bender.yml) and [Bender.lock](../Bender.lock).
Each core has its own manifest and lockfile under `vrtl/<core>/`: the manifest
selects revisions and the lock records the resolved graph.

| Package | Revision | Use |
| --- | --- | --- |
| ETISS | `7e232a74be1083d8f19b0d64b6a956d02727e6e6` | ISS; built from source if no installed package is found |
| ETISS-SC | `682b09bdd5911a4cca0d80c97545bebc933b2005` | SystemC integration and its nested libraries |
| SystemC-Components | `8cb7896af4c00db2b50494bb8ead240b271906a6` | SystemC discovery modules |
| VPV-Peripherals | `943ce229afb8dea5ff10e7070626d99a0d4361f4` | Peripheral models |

These are the former root submodule revisions. Upstream repositories still have
their own nested Git submodules; Bender checks them out recursively at the
commits recorded by their parent trees. Do not disable Bender's Git-submodule
support. These C++ repositories have no Bender manifests, so Bender 0.32.1 emits
missing-manifest/package-name warnings. Their sources are consumed through
`bender path`, not through Bender-generated RTL source lists.

The root SystemC-Components package supplies CMake discovery modules. The compiled
`scc` library comes from ETISS-SC's own pinned submodule, at a different revision.
This preserves the existing build arrangement.

## RTL dependency scopes

| Scope | Direct dependency | Preserved revision |
| --- | --- | --- |
| [cv32e40p](../vrtl/cv32e40p/Bender.yml) | CV32E40P | `842bf0676f50589b84eea5fe2954eaf71b03a669` |
| cv32e40p | FPnew | `4a241d48e7e16ebd146423769828fdcd7e90de61` (v0.6.1) |
| [cv32e40s](../vrtl/cv32e40s/Bender.yml) | CV32E40S | `b8d1efba11d878caa0e78021b37f67d960d82af8` |
| [cva6](../vrtl/cva6/Bender.yml) | CVA6 | `a7ad3ec195bdf2930504a70e11448b6bc36d731d` |
| cva6 | Xilinx AXI–TLM | `f655e5ec6e911a7ed22308cebedd7fdb9fb7dbea` |
| [uquintus](../vrtl/uquintus/Bender.yml) | Uquintus | `04d73e3ac663cad86b26e82833087c7c853eed79` |

CV32E40P and Uquintus request incompatible revisions of the same `fpnew`
package. Their independent graphs preserve both requirements without forcing
one core onto the other's dependencies. CV32E40P's manifest also pins compatible
versions of `common_cells`, `fpu_div_sqrt_mvp` and `tech_cells_generic` to keep
its legacy upstream dependency graph resolvable.

CMake locates clean pinned checkouts with `bender path --checkout`, then imports
ordered sources, include directories and defines from `bender sources --flatten`.
FIVP's wrappers and Verilator options remain local. The source selection depends
on the manifests available at each pinned revision:

| Core | Source-list authority and compatibility adjustments |
| --- | --- |
| Uquintus | Upstream `Bender.yml`, target `rtl`, package `uquintus` with `--no-deps`. Source paths map to an isolated export carrying the native SACC patch; the wrapper selects RV32IM and disables the imported FPU. |
| CV32E40P | Upstream `cv32e40p_manifest.flist`, imported by Bender through `Sources.yml.in`; omit the unused tracer package and add the FP wrapper missing from the list. FPnew and its nested common-cell/divider manifests supply the existing FPU subset. |
| CV32E40S | Upstream `cv32e40s_manifest.flist`, imported through `Sources.yml.in`; omit unused RVFI files and replace the upstream wrapper with FIVP's wrapper. |
| CVA6 | Upstream `Bender.yml` with a local manifest patch fixing missing/stale entries and include directories. Its list includes additional peripheral/helper modules, which are not instantiated by FIVP's top. |

The legacy CV32E40P/CVA6 Bender manifests contain stale paths; CV32E40S has no
upstream Bender manifest at this revision. Compatibility templates and patches
live beside the respective core's CMake file. They describe exceptions instead
of maintaining duplicate complete RTL inventories. Keep these adjustments tied
to the dependency pins and review them when updating a core.

Source-only manifest views are generated under `<build>/_deps/`, with links to
the clean upstream files. Only the copied manifest is patched; upstream RTL and
dependency lockfiles are not modified. FPnew's source-only manifests omit their
dependency declarations so the compiled common-cell/divider sources remain at
FPnew's nested gitlink revisions, rather than the separately resolved Bender
graph versions. Uquintus's dependency graph still resolves its FPnew package,
even though `--no-deps` excludes that package's RTL from this configuration.

The importer checks for empty lists, missing files, stale file filters and
conflicting macro values across selected source groups. The latter cannot be
represented faithfully by FIVP's single Verilator invocation. Selected targets
also contribute Bender's `TARGET_<TARGET>` defines. Upstream manifests, file
lists and local templates/patches are CMake reconfiguration inputs.
Use a fresh build for this source-list migration and regenerate injection
dictionaries and campaign references: source ordering can change generated
model identifiers even when the compiled RTL file set is preserved.

## Configure and update

Run `make deps VP=uquintus` to fetch shared packages and the selected core's
graph, or let CMake request sources as needed. Equivalent Bender commands are:

```sh
bender checkout
bender -d vrtl/uquintus checkout
```

Use `BENDER=/path/to/bender` with Make, or
`-DFIVP_BENDER_EXECUTABLE=/path/to/bender` with CMake. Dependency lookups use
`bender -d <scope> path --checkout <package>` and check that the corresponding
lock did not change. The selected core's manifest, lock and existing local
override file are tracked as CMake reconfiguration inputs.
Missing tools, a missing lock, dirty source checkouts, missing nested submodules
and failed patches stop configuration with a diagnostic.

For an intentional dependency update:

1. Change the exact revision in the relevant scope's `Bender.yml`.
2. Run `bender update` at the root for runtime dependencies, or
   `bender -d vrtl/<core> update` for a core, and inspect that scope's `Bender.lock`.
3. Adapt the relevant shared-library patches in `lib/patches/`, and core RTL
   patches and source-list adapters under `vrtl/<core>/`, if needed.
4. Configure a fresh build and run the relevant shared and native tests.
5. Commit the manifest, lock and any patch changes together.

`Bender.local` and `.bender/` are ignored in every scope. Put core overrides in
`vrtl/<core>/Bender.local`, and shared runtime overrides at the repository root.
A local path override can change the
lock to contain a machine-local path after `bender update`; do not commit that
lock. CMake's `FIVP_*_SOURCE_DIR` cache entries report resolved paths and are not
independent dependency overrides. Use Bender to select sources.

For shared caches, Bender supports `BENDER_DB_DIR`. Nested Git submodules still
need accessible upstreams or local Git mirrors when creating a fresh checkout;
a populated Bender bare-repository cache alone does not supply all nested objects.

## Patches and generated sources

CMake exports the clean pinned sources, including nested submodules, to
`<build>/_deps/fivp-etiss-src` and `<build>/_deps/fivp-etiss-sc-src`. ETISS uses
the unmodified pinned source; ETISS-SC receives `lib/patches/etiss-sc.patch`.
The ETISS export isolates files generated by its build from the Bender checkout.
It is prepared only when the source fallback is needed, or when explicitly
preparing standalone dependencies. Git metadata and ignored build outputs do
not enter these copies.

A source/patch stamp avoids recreating an unchanged copy. Changes to source
revisions, patch contents or whether a patch is applied rebuild the copy; a
failed replacement preserves the previous one. Treat these directories as
generated files: persistent dependency changes need an updated pin or a tracked
patch. Reconfiguring replaces an older patched ETISS export with the unpatched
export. The raw Bender checkouts must remain clean.

Uquintus uses the same export mechanism for
`vrtl/uquintus/patches/native-sacc-third-source.patch`, combining the native
SACC instruction and its third-source route. The patch records the original
CompaSPEc patch hashes and applies to the unchanged Uquintus pin. Both the
SACC-disabled and SACC-enabled RV32IM profiles use
`<build>/_deps/fivp-uquintus-sacc-src`; `FIVP_UQUINTUS_SACC` controls elaboration.
Bender still supplies the source ordering and include paths, which CMake maps
to that patched export. See the [Uquintus guide](uquintus.md).

### Building an installed ETISS

Prepare the sources without configuring a simulator or requiring its
SystemC/Verilator dependencies:

```sh
cmake -DFIVP_DEPENDENCY_BUILD_DIR="$PWD/build/dependencies" \
  -P cmake/PrepareDependencies.cmake
cmake -S build/dependencies/_deps/fivp-etiss-src -B build/etiss \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PWD/build/etiss-install" \
  -DETISS_ENABLE_SYNCTIME_EXCEPTIONS=ON
cmake --build build/etiss --parallel 2
cmake --install build/etiss
```

Then configure FIVP with `-DETISS_PREFIX="$PWD/build/etiss-install"`.
`ETISS_ENABLE_SYNCTIME_EXCEPTIONS=ON` is required by the pinned ETISS-SC
integration: its `syncTime` callback returns exception codes, including
`CPUFINISHED`, to stop the ISS. Keep ETISS's exported ABI definitions consistent
with the installed library. Omitting an installed package lets FIVP build the
same unmodified pinned source in its own build tree, defaulting this option to
`ON`. An explicit or cached `OFF` setting is rejected during configuration;
reconfigure with `-DETISS_ENABLE_SYNCTIME_EXCEPTIONS=ON`. FIVP configuration
does not modify an installed ETISS package; rebuild an incompatible installation
with the required option instead of adding a definition only to its consumers.

The source fallback also builds every architecture/JIT plugin registered by
ETISS's configuration, including optional JITs only when enabled. These shared
libraries are loaded at runtime from `<build>/lib/etiss/lib/plugins/`; linking
`libETISS.so` alone does not build them. The `etiss-sc` target depends on the
`fivp-etiss-plugins` aggregate, so normal and explicit simulator-target builds
include the plugins. Installed ETISS packages must already supply their plugins.

Rebuild installed ETISS packages prepared with the retired
`etiss.patch` to remove its ISA exclusions and reserved-instruction termination
behavior.

## Existing checkouts and scope

Use a fresh FIVP build directory when migrating from the submodule-based build;
old CMake caches reference `lib/etiss`, `lib/etiss-sc`, `lib/scc` and `lib/vpvper`.
Any such directories left on disk are ignored and unused by the new build.
Keep them if they contain local changes; remove them manually only after saving
anything needed. FIVP no longer tracks these directories as Git submodules.

All FIVP-owned FetchContent declarations have been replaced by Bender lookups.
Existing `_deps/*_rtl-src` and `_deps/axitlm-src` checkouts are no longer used.
Nonempty `FETCHCONTENT_SOURCE_DIR_*` overrides for these packages are rejected;
remove them and use the relevant Bender scope to select sources. Use a fresh
build directory when migrating so generated models refer to the new source paths.
SystemC, Boost, HDF5, Verilator and vrtlmod remain externally installed prerequisites.
