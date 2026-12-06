## Schema and format facts

`schema(category=..., query=..., details=True)` reads the same catalog used by
lint. Categories include blueprint/material/niagara/scene/asset/common and
reflection aliases such as `component` and `material_expression`. Follow the
returned `schema_path` index. Function queries resolve inherited functions;
target queries provide instance-dependent properties and pins. Refresh catalogs
after changing reflected Blueprint classes or plugin builds.

`schema_key` identifies the catalog used by the current action;
`workspace_schema_key` identifies the workspace's historical binding.
Offline actions return `bridge_contacted=False` and do not claim measured bridge
availability. A stale merge session includes executable abort/retry instructions;
old snapshots are read under the current schema before comparison.

- Material sections: `[asset]` properties, `[graph]` expressions and connections.
  `out.BaseColor`, `out.EmissiveColor` and other root pins use engine names.
  Custom inputs and TextureSample mip pins are derived from each declaration.
  Custom Inputs can declare only InputName and use graph links for the source;
  UE derives connection masks and output indices. Explicit members remain checked.
  Texture FunctionInputs require a Preview connection.
- MI sections: `[scalar]`, `[vector]`, `[texture]`, `[switch]` and other
  supported override sections. Omitted overrides inherit from the parent.
- Blueprint: `[variables]`, `[components]`, `[graph EventGraph]`, and
  `[function Name(A: float) -> (Result: bool)]`. Functions have implicit
  `entry` / `result` nodes; local variables are scoped to their function and used
  with `VariableGet(name)` / `VariableSet(name)`. New components and functions
  can be referenced in the same publication.
- `[interfaces]` lists generated interface class paths; `[dispatchers]` contains
  signatures such as `Changed(Value: float)`. Both support addition/removal;
  dispatcher signatures support edits. An implemented function retains its
  interface's declared parameter names and types.
- `Branch`, `Sequence`, `Reroute` and `Comment` are supported Blueprint aliases.
  Multiple exec paths may join one exec input; each exec output and data input
  accepts one connection. DynamicCast result pins use the stable `AsResult` name.
- Calls use `CallFunction(Owner.Function)` or `CallFunction(self.Function)`.
  The bridge selects the native specialized node host, including array calls.
- Blueprint creation honors `ParentClass` and `BlueprintType` (`normal`, `const`,
  `macro_library`, `interface`, `function_library`). Existing types are verified.
- Niagara stacks and scene groups have distinct formats; load their workflow
  guides before authoring them. Schema support flags identify writable fields.
