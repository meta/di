# Errors

Every mistake the library can see before your binary runs is a compile error
with the same shape: a first line that stands on its own, then an indented
`path:` line when a dependency chain explains it, and a `fix:` line. Long paths
keep their first three and last two steps:

<!-- golden: cycle7_elided -->
```text
di: dependency cycle through `di_diag_test::Dep<0, 1>`
  path: `di_diag_test::Dep<0, 1>` -> `di_diag_test::Dep<1, 2>` -> `di_diag_test::Dep<2, 3>` -> ... -> `di_diag_test::Dep<6, 0>` -> `di_diag_test::Dep<0, 1>` (7 nodes)
  fix:  remove one dependency on this path; a graph built at startup cannot contain a cycle
```

After the first error, one `also:` line names each other key no module binds
(with up to three of the impls that need it) and each other binding without a
valid recipe, so one build lists everything a new module still lacks.

## Where each check runs

| Where checked | Meaning |
|---|---|
| recipe site | wherever a recipe is compiled: the module's owner TU for its bindings, a test TU for its fakes |
| owner TU | a file that compiles the module's analysis: the one that instantiates `di::Container<M>` or `di::LazyContainer<M>`, or a file that calls `di::graphInfo<M>()` or `di::buildOrder<M>()` |
| unit owner TU | the file that instantiates `di::Unit<M>`, which checks the unit against its summary |
| test TU | a test file using `di::testing::TestContainer` |
| any TU | any file that calls the member that checks it (the container's constructor, `get`, `tryGet`, `shared` or `create`, or `di::provide`), including a holder TU that only includes the module's header |
| runtime | thrown while the program runs |

The tables below list every compile error the library reports, with the
compile-fail cases (in `tests/negative/`) that pin its exact text. Every case
under "any TU" is a holder TU that only includes the module's header, and every
case under "owner TU" compiles the analysis, so the column is checked against
the cases. In the first line, `T` stands for the type names the real message
prints.


## Keys and the graph

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| No binding for a requested key | no binding for `T` (required by `T`) | owner TU | [guide](../guide/01-first-service.md#if-you-forget-a-binding) | `unbound`, `docs_first_unbound`, `docs_outage_missing_client` |
| A key bound twice | `T` is bound twice in `T` (to `T` and to `T`) | owner TU | [guide](../guide/02-modules.md#example-compose-modules-from-different-teams) | `duplicate`, `docs_teams_duplicate` |
| Two keys with the same hash | keys `T` and `T` have the same FNV-1a-64 hash | owner TU |  | `hash_collision` |
| A dependency cycle | dependency cycle through `T` | owner TU | [guide](../guide/13-cycles.md) | `cycle3`, `cycle7_elided`, `cycle_through_provider`, `docs_cycle` |
| A module entry that is not one | `int` is not a module entry in `T` | owner TU |  | `not_a_module_entry`, `incomplete_entry` |
| A key that is not a root | `T` is not exported by `T`: with `di::Roots` declared, only roots have getters | any TU |  | `unexported_get` |
| A graph query on a broken module | dependency cycle through `T` | owner TU |  | `graph_query_broken_module`, `graph_query_unbound` |
| Graph resolution asked for at runtime | call to consteval function `topologicalOrder` | owner TU |  | `runtime_resolution` |

## Instances

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| An Instance not provided, or provided wrongly | `T` is declared with `di::Instance` in `T` but not provided | any TU | [guide](../guide/02-modules.md#example-values-from-main-instance-and-provide) | `missing_instance`, `extra_instance`, `duplicate_provide`, `lazy_missing_instance` |
| A move-only value provided by copy | di::provide() copies an lvalue, and this type is move-only | any TU |  | `provide_moveonly_lvalue` |

## Recipes

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| An impl this file cannot see | `T` (bound to `T`) is an incomplete type in this TU | recipe site |  | `incomplete_impl` |
| No recipe | no recipe for `T`: it is not an aggregate and declares no `using Deps` | recipe site |  | `unconstructible`, `no_recipe_private_fields` |
| Two recipes | `T` has two recipes: it is an aggregate and declares `using Deps` | recipe site |  | `ambiguous` |
| `di::Ctor` on an aggregate | `di::Ctor` on aggregate `T` would value-initialize the fields it does not list | recipe site |  | `ctor_on_aggregate` |
| No constructor matches the recipe | `T` has no constructor taking (`T`) | recipe site |  | `ctor_mismatch`, `ctor_mismatch_private_fields`, `template_unconstructible` |
| `using Deps` without a constructor taking it | `T` declares `using Deps = di_diag_test::Deps0` but no constructor taking it | recipe site |  | `deps_no_ctor` |
| An aggregate that cannot be injected field by field | `T` cannot be brace-initialized from exactly its fields | recipe site |  | `count_mismatch`, `c_array_field`, `ref_to_shared_ptr_field` |
| A `di::CoFn` factory's result | the `di::CoFn` factory for `T` must return a `folly::coro::movable_task` of it, of `std::unique_ptr` or of `std::shared_ptr` | recipe site |  | `bad_cofn_result`, `cofn_pinned_result` |
| A request that is not injectable | `T` asks for `T` by value, which is not injectable | recipe site |  | `value_unbound` |

## Requests

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| An absent key requested as an object | `T` requests `T`, but `T` is `di::Absent` in `T` | owner TU | [guide](../guide/02-modules.md#example-optional-dependencies) | `absent_required_by_reference`, `scope_reads_absent_by_reference` |
| Shared ownership of a `di::Inline` object | `T` asks for `std::shared_ptr<di_diag_test::I<0>>` but `T` is `di::Inline` (reference only) | owner TU |  | `inline_shared_request`, `scope_seed_shared` |
| A shape that does not match the key's lifetime | `T` requests `T` from `T`, which is `di::Transient` | owner TU | [guide](../guide/06-runtime-objects.md) | `transient_by_reference`, `unique_from_node`, `value_from_node`, `value_of_interface` |
| A request for a selector | `T` requests `di::SelectorOf<di_diag_test::IFoo>`, which only its `di::Select` reads | owner TU | [guide](../guide/07-feature-gates.md) | `selector_requested` |

## Reading the container

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| Reading a key that has no object | `T` is `di::Absent` in `T`: it has no object | any TU |  | `get_of_absent`, `create_of_absent`, `lazy_shared_of_absent` |
| `get` of a transient key, `create` of a single object | `T` is `di::Transient` in `T`: every request makes a new object | any TU | [guide](../guide/06-runtime-objects.md#example-a-fresh-object-for-every-requester-transient) | `get_of_transient`, `create_of_node` |
| Shared ownership of a `di::Inline` key | `T` is `di::Inline` in `T`: it has no shared getter | any TU |  | `shared_on_inline` |
| `get` of a skippable key, `tryGet` of a key always built | `T` is declared `di::MaySkip` in `T`: a `di::Select` may skip it | any TU | [guide](../guide/07-feature-gates.md#example-reading-a-key-that-may-have-been-skipped) | `get_of_may_skip`, `try_get_of_live_key`, `try_get_of_transient` |

## Overrides and identity

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| An override with nothing to replace | `di::Override<di_diag_test::IA, di_diag_test::Other>` in `T` overrides nothing: no module binds `T` | owner TU | [guide](../guide/11-harness.md) | `override_without_base` |
| A key overridden twice | `T` is overridden twice in `T` (with `T` and with `T`) | owner TU |  | `duplicate_override` |
| A scope key overridden twice | `T` is overridden twice in `T` (with `T` and with `T`) | owner TU |  | `scope_duplicate_override` |
| An override of an Instance or a seed | `T` is a `di::Instance` of `T`; `di::Override` replaces bindings only | owner TU |  | `override_of_instance` |
| An override of a scope seed | `T` is a seed of scope `T`; `di::Override` replaces bindings only | owner TU |  | `scope_override_of_seed` |
| An override that splits a shared object | overriding `T` alone splits `T`, which also serves `T` | owner TU | [guide](../guide/11-harness.md#example-override-one-key-of-a-shared-object) | `override_splits_group`, `override_splits_alias_group` |
| An override and a `di::Select` | the `di::Override` of `T` in `T` has a `di::Select` impl; an override cannot add a selector | owner TU | [guide](../guide/07-feature-gates.md) | `override_with_select`, `override_of_select_alternative` |
| An override of a key inside a unit | `T` is bound inside the separately compiled `T`, which `di::Override` cannot reach | owner TU | [guide](../guide/14-build-speed.md) | `override_of_unit_key` |
| One object, two recipes | `T` and `T` are both bound to `T`, which makes them one object, but their bindings disagree on its recipe | owner TU |  | `identity_conflict` |
| An Alias or Project that cannot serve its key | `di::Alias<di_diag_test::IB, di_diag_test::IA>`: `T`, which serves `T`, is not a `T` | owner TU |  | `alias_not_convertible`, `alias_of_inline`, `project_not_convertible`, `project_of_inline` |
| An Alias of an absent, transient or factory key | `di::Alias<di_diag_test::ISystemClock, di_diag_test::IClock>` serves `T`, which is `di::Absent` | owner TU |  | `alias_of_absent`, `alias_of_transient`, `alias_of_factory` |

## Scopes

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A long-lived object holding a short-lived one | `T` lives as long as `T` but requests `T`, which lives only in scope `T` | owner TU | [guide](../guide/05-scopes.md#if-a-long-lived-object-asks-for-a-short-lived-one) | `captive_dependency`, `captive_between_scopes`, `captive_outer_scope_reads_inner` |
| A key bound in a scope and its parent | `T` is bound both in `T` and in its scope `T` | owner TU |  | `scope_shadows_parent` |
| A scope reading a key nobody binds | no binding for `T` (required by `T` in scope `T`) | owner TU |  | `scope_reads_unbound_key` |
| A scope factory with the wrong seeds | no binding for `di::ScopeFactory<di_diag_test::RequestScope(int)>` (required by `T`) | owner TU |  | `scope_signature_mismatch` |
| An enclosing override that changes a scope key | an enclosing module overrides `T` of scope `T` as `di::Inline`, but the scope binds it as shared | owner TU |  | `scope_override_changes_kind`, `scope_override_of_parent_key` |
| Async work in a sync scope | scope `T` is entered synchronously (`di::Scope`) but `T` is built asynchronously (by `di::CoFn<&di_diag_test::load>`) | owner TU |  | `sync_scope_with_async_node`, `sync_scope_contains_async_scope` |
| An over-aligned inline object or seed | over-aligned di::Inline impl or scope seed | owner TU |  | `scope_overaligned_seed` |

## Async and placement

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| `di::SyncOnly` with async work | `T` declares `di::SyncOnly` but `T` is built asynchronously (by `di::CoFn<&di_diag_test::makeCache>`) | owner TU | [guide](../guide/06-runtime-objects.md#example-one-connection-per-endpoint-factory) | `sync_only_with_async_node`, `sync_only_with_background`, `sync_only_with_co_cleanup`, `sync_only_with_parallel`, `sync_only_counted_factory`, `sync_only_async_export` |
| Execution modifiers that do not apply | the binding for `T` has more than one execution modifier | owner TU | [guide](../guide/08-placement.md) | `two_execution_modifiers`, `parallel_on_async`, `on_not_an_executor` |

## Transient keys and factories

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A transient binding that cannot be transient | `T` requests `di::Background&` but is `di::Transient`; only objects the container owns have a Background | owner TU | [guide](../guide/06-runtime-objects.md) | `transient_background`, `transient_co_cleanup`, `transient_cofn`, `transient_inline`, `transient_not_deletable`, `transient_placed`, `transient_shared_fn` |
| A factory binding that cannot make products | `T` requests `di::Background&` but is a `di::Factory` product; only objects the container owns have a Background | owner TU | [guide](../guide/06-runtime-objects.md) | `factory_background`, `factory_co_cleanup`, `factory_cofn`, `factory_ctor`, `factory_inline`, `factory_no_deps_ctor`, `factory_not_deletable`, `factory_placed`, `factory_result` |

## Feature gates and policies

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A `di::Select` that cannot select | alternative `T` of `di::Select` for `T` does not implement `T` | owner TU | [guide](../guide/07-feature-gates.md) | `select_alternative_not_a_key_impl`, `select_cleanup_alternative`, `select_cofn_alternative`, `select_duplicate`, `select_inline`, `select_pick_result`, `select_single_alternative`, `select_transient` |
| `di::MaySkip` that does not match the graph | `T` may be skipped (only alternative `T` of `di::Select` for `T` needs it) but is not declared | owner TU | [guide](../guide/07-feature-gates.md#example-reading-a-key-that-may-have-been-skipped) | `may_skip_undeclared`, `may_skip_never_skipped`, `may_skip_unbound` |
| An edge a policy forbids | `T` requests `T` (bound to `T`), which policy `T` forbids: handlers reach storage through repositories | owner TU | [guide](../guide/09-policies.md) | `policy_violation`, `policy_violation_alternative_edge`, `policy_violation_in_scope`, `policy_violation_via_alias`, `policy_violation_via_select` |
| A policy that is not one | `int` in `di::Policies` of `T` is not an edge policy | owner TU |  | `policy_not_a_policy` |

## Units

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A unit's summary that does not match its graph | export `T` of `T` needs `T`, which its `di::Needs` does not list | unit owner TU | [guide](../guide/14-build-speed.md) | `export_needs_missing`, `export_needs_extra`, `export_async_mismatch`, `export_impl_mismatch`, `export_may_skip`, `export_unbound`, `needs_bound_key` |
| An export that is not one shared object | `T` exports `T`, which it binds as `di::Inline`; an export is one object its consumers share | unit owner TU |  | `export_inline`, `export_transient`, `export_bad_modifier` |
| An entry a unit cannot have | `T` is separately compiled (it has `di::Export` entries) and cannot declare `di::Instance<di_diag_test::Config>` | unit owner TU |  | `unit_entry_instance`, `unit_entry_roots`, `unit_entry_scope`, `unit_in_unit`, `unit_without_exports` |
| A root that composes units wrongly | dependency cycle through `T` (exported by `T`) | owner TU |  | `unit_cycle`, `unit_duplicate_export`, `unit_duplicate_impl`, `unit_export_bound_in_root`, `unit_import_absent`, `unit_import_transient`, `unit_need_unbound` |
| Units where they are not supported yet | `T` contains separately compiled modules (`T`); `di::LazyContainer` does not support them yet | owner TU |  | `units_unsupported_lazy`, `units_unsupported_scope`, `units_unsupported_test_base` |

## Type adapter

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A policy nobody binds | `T` (bound in `T`) instantiates `T` with policy `T`, which no module binds | owner TU | [guide](../guide/12-static-policies.md) | `policy_unbound`, `policy_unbound_in_override` |
| A policy bound or overridden wrongly | policy `T` is bound twice in `T` (to `T` and to `T`) | owner TU | [guide](../guide/12-static-policies.md) | `bind_type_duplicate`, `policy_override_without_base`, `policy_override_duplicate`, `policy_override_modifiers`, `policy_key_bound` |

## di::Probe

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A constructor probing cannot see | `T` is an aggregate, so its recipe is deduced; `di::Probe` does not apply | recipe site | [guide](../guide/17-probe.md) | `probe_aggregate`, `probe_none`, `probe_same_arity`, `probe_multi_arity`, `probe_greedy`, `probe_greedy_constrained`, `probe_undeduced`, `probe_conflicting_conversion` |

## Test bases

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A test base option that does not apply | `int` is not a `di::testing::TestBase` option | test TU | [guide](../guide/10-unit-tests.md) | `test_base_bad_option`, `test_base_real_unbound`, `test_automocks_mismatch`, `test_defaults_not_an_instance` |
| `mock<I>()` on a key without one mock | `T` is `di::Absent` in `T`: it starts absent, not mocked | test TU | [guide](../guide/10-unit-tests.md#example-expect-a-call-on-a-mock) | `test_mock_of_absent`, `test_mock_of_factory`, `test_mock_of_real_key`, `test_mock_of_real_sibling`, `test_mock_of_selector`, `test_mock_of_transient`, `test_mock_without_mockfor`, `test_mockfor_not_a_mock` |
| A test fake that does not fit its key | `T` requests `T`, but `T` is `di::Absent` in `T` | test TU | [guide](../guide/11-harness.md) | `test_fake_absent_by_reference`, `test_fake_absent_key_without_mockfor`, `test_fake_background`, `test_fake_placed`, `test_fake_shared_of_inline`, `test_fake_transient_by_reference`, `test_fake_transient_mismatch`, `test_fake_unique_from_node`, `test_fake_value_from_node`, `test_fake_value_of_interface`, `test_fake_without_recipe` |
| A test override that cannot replace its key | `T` does not implement `T`, which follows an overridden key | test TU | [guide](../guide/11-harness.md#example-replace-one-key-in-one-test) | `test_override_follower_not_convertible`, `test_override_instance`, `test_override_no_keys`, `test_override_of_transient`, `test_override_splits_group`, `test_override_unbound`, `test_provide_not_an_instance`, `test_shared_of_inline_key` |
| A scope test base whose parent does not fit | `T` declares `T` more than once, so `di::testing::Parent<di_diag_test::App>` is ambiguous | test TU |  | `test_scope_parent_ambiguous`, `test_scope_parent_key_unbound`, `test_scope_parent_lacks_scope`, `test_scope_parent_not_a_module`, `test_scope_two_parents` |

## Compiler

| Error | First line | Where checked | Guide | Cases |
|---|---|---|---|---|
| A compiler older than clang 21 | facebook::di needs clang >= 21 | any TU |  | `compiler_floor` |

## Runtime errors

These are thrown while the program runs. Each one is thrown only after
everything the failing phase started has been released.

| Error | When | What it carries |
|---|---|---|
| `di::StartupError` | `co_build()` failed: a node threw, startup was cancelled, or the build deadline passed; rollback has finished | `failingKey`, `primary` (the node's exception, or `di::DeadlineExceeded`), `secondary` (other failures, rollback's included) |
| `di::ShutdownError` | teardown finished and at least one step failed | the same fields, for the teardown phase |
| `di::DeadlineExceeded` | the build deadline passed | the primary error of a `di::StartupError` |
| `di::CycleError` | a test override's recipe closes a cycle | `path`, the keys around the cycle |
| `di::StoppedError` | a request reached a container whose teardown has started | the message |

The container also stops the program, with every in-flight step named, when a
rollback or teardown deadline passes: destructors cannot be cancelled. A few
`di:` messages are runtime logic errors rather than compile errors: a
`di::Fn` factory that returns null, `TestContainer` configuration after first
use, and a test Instance that is neither defaulted nor provided.
