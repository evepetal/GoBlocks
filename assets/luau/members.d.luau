-- GoBlocks type definitions, the hand-written part.
--
-- The script editor's type checker (engine/codeedit/luau_types.cpp) reads
-- this file together with the class database. The database gives every
-- class, property and enum; this file gives what the database does not
-- know: data types, global functions, and the methods and events of
-- classes.
--
-- How it is read:
--   * A `declare extern type <Class> with ... end` block whose class is in
--     the database is merged into that class: these lines are added after
--     the class's properties. Its `extends` comes from the database, so
--     the blocks below leave it out.
--   * Everything else is passed to Luau unchanged, before the classes.
--
-- List only what GoBlocks really implements (engine/script and the modules
-- that add methods and events), so suggestions never offer something that
-- fails when it runs. editor_headless checks every method listed here
-- exists. Names and signatures follow the public engine API.

-- ---------------------------------------------------------------- events

declare extern type RBXScriptConnection with
    Connected: boolean
    function Disconnect(self): ()
end

declare extern type RBXScriptSignal with
    function Connect(self, callback: (...any) -> ()): RBXScriptConnection
    function ConnectParallel(self, callback: (...any) -> ()): RBXScriptConnection
    function Once(self, callback: (...any) -> ()): RBXScriptConnection
    function Wait(self): ...any
end

-- ---------------------------------------------------------------- data types

declare extern type Vector3 with
    X: number
    Y: number
    Z: number
    Magnitude: number
    Unit: Vector3
    function Abs(self): Vector3
    function Ceil(self): Vector3
    function Floor(self): Vector3
    function Sign(self): Vector3
    function Dot(self, other: Vector3): number
    function Cross(self, other: Vector3): Vector3
    function Angle(self, other: Vector3, axis: Vector3?): number
    function Lerp(self, goal: Vector3, alpha: number): Vector3
    function Max(self, ...: Vector3): Vector3
    function Min(self, ...: Vector3): Vector3
    function FuzzyEq(self, other: Vector3, epsilon: number?): boolean
    function __add(self, other: Vector3): Vector3
    function __sub(self, other: Vector3): Vector3
    function __mul(self, other: Vector3 | number): Vector3
    function __div(self, other: Vector3 | number): Vector3
    function __idiv(self, other: Vector3 | number): Vector3
    function __unm(self): Vector3
end

declare Vector3: {
    new: (x: number?, y: number?, z: number?) -> Vector3,
    fromNormalId: (normal: EnumNormalId) -> Vector3,
    fromAxis: (axis: EnumItem) -> Vector3,
    zero: Vector3,
    one: Vector3,
    xAxis: Vector3,
    yAxis: Vector3,
    zAxis: Vector3,
}

declare extern type Vector2 with
    X: number
    Y: number
    Magnitude: number
    Unit: Vector2
    function Abs(self): Vector2
    function Ceil(self): Vector2
    function Floor(self): Vector2
    function Sign(self): Vector2
    function Dot(self, other: Vector2): number
    function Cross(self, other: Vector2): number
    function Angle(self, other: Vector2, isSigned: boolean?): number
    function Lerp(self, goal: Vector2, alpha: number): Vector2
    function Max(self, ...: Vector2): Vector2
    function Min(self, ...: Vector2): Vector2
    function FuzzyEq(self, other: Vector2, epsilon: number?): boolean
    function __add(self, other: Vector2): Vector2
    function __sub(self, other: Vector2): Vector2
    function __mul(self, other: Vector2 | number): Vector2
    function __div(self, other: Vector2 | number): Vector2
    function __unm(self): Vector2
end

declare Vector2: {
    new: (x: number?, y: number?) -> Vector2,
    zero: Vector2,
    one: Vector2,
    xAxis: Vector2,
    yAxis: Vector2,
}

declare extern type CFrame with
    Position: Vector3
    Rotation: CFrame
    X: number
    Y: number
    Z: number
    LookVector: Vector3
    RightVector: Vector3
    UpVector: Vector3
    XVector: Vector3
    YVector: Vector3
    ZVector: Vector3
    function Inverse(self): CFrame
    function Lerp(self, goal: CFrame, alpha: number): CFrame
    function Orthonormalize(self): CFrame
    function ToWorldSpace(self, ...: CFrame): ...CFrame
    function ToObjectSpace(self, ...: CFrame): ...CFrame
    function PointToWorldSpace(self, ...: Vector3): ...Vector3
    function PointToObjectSpace(self, ...: Vector3): ...Vector3
    function VectorToWorldSpace(self, ...: Vector3): ...Vector3
    function VectorToObjectSpace(self, ...: Vector3): ...Vector3
    function GetComponents(self): (number, number, number, number, number, number, number, number, number, number, number, number)
    function ToEulerAngles(self, order: EnumItem?): (number, number, number)
    function ToEulerAnglesXYZ(self): (number, number, number)
    function ToEulerAnglesYXZ(self): (number, number, number)
    function ToOrientation(self): (number, number, number)
    function ToAxisAngle(self): (Vector3, number)
    function FuzzyEq(self, other: CFrame, epsilon: number?): boolean
    function __mul(self, other: CFrame): CFrame
    function __mul(self, other: Vector3): Vector3
    function __add(self, other: Vector3): CFrame
    function __sub(self, other: Vector3): CFrame
end

declare CFrame: {
    new: ((x: number?, y: number?, z: number?) -> CFrame)
        & ((position: Vector3) -> CFrame)
        & ((position: Vector3, lookAt: Vector3) -> CFrame)
        & ((x: number, y: number, z: number, qX: number, qY: number, qZ: number, qW: number) -> CFrame)
        & ((x: number, y: number, z: number, r00: number, r01: number, r02: number, r10: number, r11: number, r12: number, r20: number, r21: number, r22: number) -> CFrame),
    lookAt: (at: Vector3, lookAt: Vector3, up: Vector3?) -> CFrame,
    lookAlong: (at: Vector3, direction: Vector3, up: Vector3?) -> CFrame,
    Angles: (rx: number, ry: number, rz: number) -> CFrame,
    fromEulerAnglesXYZ: (rx: number, ry: number, rz: number) -> CFrame,
    fromEulerAnglesYXZ: (rx: number, ry: number, rz: number) -> CFrame,
    fromOrientation: (rx: number, ry: number, rz: number) -> CFrame,
    fromAxisAngle: (axis: Vector3, angle: number) -> CFrame,
    fromMatrix: (position: Vector3, vX: Vector3, vY: Vector3, vZ: Vector3?) -> CFrame,
    fromRotationBetweenVectors: (from: Vector3, to: Vector3) -> CFrame,
    identity: CFrame,
}

declare extern type Color3 with
    R: number
    G: number
    B: number
    function Lerp(self, goal: Color3, alpha: number): Color3
    function ToHSV(self): (number, number, number)
    function ToHex(self): string
end

declare Color3: {
    new: (r: number?, g: number?, b: number?) -> Color3,
    fromRGB: (r: number?, g: number?, b: number?) -> Color3,
    fromHSV: (h: number, s: number, v: number) -> Color3,
    fromHex: (hex: string) -> Color3,
    toHSV: (color: Color3) -> (number, number, number),
}

declare extern type BrickColor with
    Name: string
    Number: number
    Color: Color3
    r: number
    g: number
    b: number
end

declare BrickColor: {
    new: (() -> BrickColor) & ((name: string) -> BrickColor) & ((number: number) -> BrickColor)
        & ((color: Color3) -> BrickColor) & ((r: number, g: number, b: number) -> BrickColor),
    palette: (index: number) -> BrickColor,
    random: () -> BrickColor,
    White: () -> BrickColor,
    Gray: () -> BrickColor,
    DarkGray: () -> BrickColor,
    Black: () -> BrickColor,
    Red: () -> BrickColor,
    Yellow: () -> BrickColor,
    Green: () -> BrickColor,
    Blue: () -> BrickColor,
}

declare extern type UDim with
    Scale: number
    Offset: number
    function __add(self, other: UDim): UDim
    function __sub(self, other: UDim): UDim
end

declare UDim: { new: (scale: number?, offset: number?) -> UDim }

declare extern type UDim2 with
    X: UDim
    Y: UDim
    Width: UDim
    Height: UDim
    function Lerp(self, goal: UDim2, alpha: number): UDim2
    function __add(self, other: UDim2): UDim2
    function __sub(self, other: UDim2): UDim2
end

declare UDim2: {
    new: ((xScale: number?, xOffset: number?, yScale: number?, yOffset: number?) -> UDim2) & ((x: UDim, y: UDim) -> UDim2),
    fromScale: (x: number?, y: number?) -> UDim2,
    fromOffset: (x: number?, y: number?) -> UDim2,
}

declare extern type Rect with
    Min: Vector2
    Max: Vector2
    Width: number
    Height: number
end

declare Rect: { new: ((minX: number?, minY: number?, maxX: number?, maxY: number?) -> Rect) & ((min: Vector2, max: Vector2) -> Rect) }

declare extern type Faces with
    Top: boolean
    Bottom: boolean
    Left: boolean
    Right: boolean
    Back: boolean
    Front: boolean
end

declare Faces: { new: (...EnumNormalId) -> Faces }

declare extern type Axes with
    X: boolean
    Y: boolean
    Z: boolean
end

declare Axes: { new: (...any) -> Axes }

declare extern type PhysicalProperties with
    Density: number
    Friction: number
    Elasticity: number
    FrictionWeight: number
    ElasticityWeight: number
end

declare PhysicalProperties: {
    new: ((material: EnumMaterial) -> PhysicalProperties)
        & ((density: number, friction: number, elasticity: number, frictionWeight: number?, elasticityWeight: number?) -> PhysicalProperties),
}

declare extern type Ray with
    Origin: Vector3
    Direction: Vector3
    Unit: Ray
    function ClosestPoint(self, point: Vector3): Vector3
    function Distance(self, point: Vector3): number
end

declare Ray: { new: (origin: Vector3, direction: Vector3) -> Ray }

declare extern type Region3 with
    CFrame: CFrame
    Size: Vector3
end

declare Region3: { new: (min: Vector3, max: Vector3) -> Region3 }

declare extern type NumberRange with
    Min: number
    Max: number
end

declare NumberRange: { new: (min: number, max: number?) -> NumberRange }

declare extern type NumberSequenceKeypoint with
    Time: number
    Value: number
    Envelope: number
end

declare NumberSequenceKeypoint: { new: (time: number, value: number, envelope: number?) -> NumberSequenceKeypoint }

declare extern type NumberSequence with
    Keypoints: { NumberSequenceKeypoint }
end

declare NumberSequence: {
    new: ((value: number) -> NumberSequence) & ((from: number, to: number) -> NumberSequence) & ((keypoints: { NumberSequenceKeypoint }) -> NumberSequence),
}

declare extern type ColorSequenceKeypoint with
    Time: number
    Value: Color3
end

declare ColorSequenceKeypoint: { new: (time: number, color: Color3) -> ColorSequenceKeypoint }

declare extern type ColorSequence with
    Keypoints: { ColorSequenceKeypoint }
end

declare ColorSequence: {
    new: ((color: Color3) -> ColorSequence) & ((from: Color3, to: Color3) -> ColorSequence) & ((keypoints: { ColorSequenceKeypoint }) -> ColorSequence),
}

declare extern type Random with
    function NextInteger(self, min: number, max: number): number
    function NextNumber(self, min: number?, max: number?): number
    function NextUnitVector(self): Vector3
    function Shuffle(self, list: { any }): ()
    function Clone(self): Random
end

declare Random: { new: (seed: number?) -> Random }

declare extern type Vector3int16 with
    X: number
    Y: number
    Z: number
end
declare Vector3int16: { new: (x: number?, y: number?, z: number?) -> Vector3int16 }

declare extern type Vector2int16 with
    X: number
    Y: number
end
declare Vector2int16: { new: (x: number?, y: number?) -> Vector2int16 }

-- ---------------------------------------------------------------- globals

declare function print(...: any): ()
declare function warn(...: any): ()
declare function typeof(value: any): string
declare function wait(seconds: number?): (number, number)
declare function spawn(callback: (...any) -> ...any): ()
declare function delay(seconds: number, callback: (...any) -> ...any): ()
declare function tick(): number
declare function time(): number
declare function elapsedTime(): number
declare function version(): string
declare function printidentity(prefix: string?): ()
declare function settings(): any
declare function UserSettings(): any
declare ypcall: typeof(pcall)
declare function collectgarbage(mode: "count"): number
declare shared: { [any]: any }

declare task: {
    wait: (seconds: number?) -> number,
    spawn: (callback: ((...any) -> ...any) | thread, ...any) -> thread,
    defer: (callback: ((...any) -> ...any) | thread, ...any) -> thread,
    delay: (seconds: number?, callback: ((...any) -> ...any) | thread, ...any) -> thread,
    cancel: (thread: thread) -> (),
    synchronize: () -> (),
    desynchronize: () -> (),
}

-- ---------------------------------------------------------------- class members

declare extern type Instance with
    Changed: RBXScriptSignal
    ChildAdded: RBXScriptSignal
    ChildRemoved: RBXScriptSignal
    DescendantAdded: RBXScriptSignal
    DescendantRemoving: RBXScriptSignal
    AttributeChanged: RBXScriptSignal
    function FindFirstChild(self, name: string, recursive: boolean?): Instance?
    function FindFirstChildOfClass(self, className: string): Instance?
    function FindFirstChildWhichIsA(self, className: string, recursive: boolean?): Instance?
    function FindFirstDescendant(self, name: string): Instance?
    function FindFirstAncestor(self, name: string): Instance?
    function FindFirstAncestorOfClass(self, className: string): Instance?
    function FindFirstAncestorWhichIsA(self, className: string): Instance?
    function WaitForChild(self, name: string, timeout: number?): Instance
    function GetChildren(self): { Instance }
    function GetDescendants(self): { Instance }
    function GetFullName(self): string
    function IsA(self, className: string): boolean
    function IsAncestorOf(self, descendant: Instance): boolean
    function IsDescendantOf(self, ancestor: Instance): boolean
    function Clone(self): Instance
    function Destroy(self): ()
    function ClearAllChildren(self): ()
    function GetAttribute(self, name: string): any
    function SetAttribute(self, name: string, value: any): ()
    function GetAttributes(self): { [string]: any }
    function GetPropertyChangedSignal(self, property: string): RBXScriptSignal
    function GetAttributeChangedSignal(self, name: string): RBXScriptSignal
    function AddTag(self, tag: string): ()
    function RemoveTag(self, tag: string): ()
    function HasTag(self, tag: string): boolean
    function GetTags(self): { string }
end

declare extern type DataModel with
    function FindService(self, className: string): Instance?
end

declare extern type BasePart with
    Touched: RBXScriptSignal
    TouchEnded: RBXScriptSignal
end

declare extern type Workspace with
    function RegisterCollisionGroup(self, name: string): ()
    function UnregisterCollisionGroup(self, name: string): ()
    function RenameCollisionGroup(self, from: string, to: string): ()
    function IsCollisionGroupRegistered(self, name: string): boolean
    function CollisionGroupSetCollidable(self, a: string, b: string, collidable: boolean): ()
    function CollisionGroupsAreCollidable(self, a: string, b: string): boolean
    function GetRegisteredCollisionGroups(self): { any }
    function GetMaxCollisionGroups(self): number
end

declare extern type PhysicsService with
    function RegisterCollisionGroup(self, name: string): ()
    function UnregisterCollisionGroup(self, name: string): ()
    function RenameCollisionGroup(self, from: string, to: string): ()
    function IsCollisionGroupRegistered(self, name: string): boolean
    function CollisionGroupSetCollidable(self, a: string, b: string, collidable: boolean): ()
    function CollisionGroupsAreCollidable(self, a: string, b: string): boolean
    function GetRegisteredCollisionGroups(self): { any }
    function GetMaxCollisionGroups(self): number
end

declare extern type Lighting with
    function GetMinutesAfterMidnight(self): number
    function SetMinutesAfterMidnight(self, minutes: number): ()
    function GetSunDirection(self): Vector3
    function GetMoonDirection(self): Vector3
    function GetMoonPhase(self): number
end

declare extern type MaterialService with
    function GetMaterialVariant(self, material: EnumMaterial, name: string): MaterialVariant?
    function GetBaseMaterialOverride(self, material: EnumMaterial): string
    function SetBaseMaterialOverride(self, material: EnumMaterial, name: string): ()
end

declare extern type RunService with
    PreRender: RBXScriptSignal
    RenderStepped: RBXScriptSignal
    PreAnimation: RBXScriptSignal
    PreSimulation: RBXScriptSignal
    Stepped: RBXScriptSignal
    PostSimulation: RBXScriptSignal
    Heartbeat: RBXScriptSignal
    function IsClient(self): boolean
    function IsServer(self): boolean
    function IsStudio(self): boolean
    function IsEdit(self): boolean
    function IsRunning(self): boolean
    function IsRunMode(self): boolean
    function BindToRenderStep(self, name: string, priority: number, callback: (deltaTime: number) -> ()): ()
    function UnbindFromRenderStep(self, name: string): ()
end

declare extern type CollectionService with
    function AddTag(self, instance: Instance, tag: string): ()
    function RemoveTag(self, instance: Instance, tag: string): ()
    function HasTag(self, instance: Instance, tag: string): boolean
    function GetTags(self, instance: Instance): { string }
    function GetTagged(self, tag: string): { Instance }
    function GetAllTags(self): { string }
    function GetInstanceAddedSignal(self, tag: string): RBXScriptSignal
    function GetInstanceRemovedSignal(self, tag: string): RBXScriptSignal
end

declare extern type BaseRemoteEvent with
    OnServerEvent: RBXScriptSignal
    OnClientEvent: RBXScriptSignal
    function FireServer(self, ...: any): ()
    function FireClient(self, player: Player, ...: any): ()
    function FireAllClients(self, ...: any): ()
end

declare extern type RemoteFunction with
    function InvokeServer(self, ...: any): ...any
    function InvokeClient(self, player: Player, ...: any): ...any
end

declare extern type DataStoreService with
    function GetDataStore(self, name: string, scope: string?): DataStore
end

declare extern type GlobalDataStore with
    function GetAsync(self, key: string): (any, any)
    function SetAsync(self, key: string, value: any, userIds: { number }?, options: any?): any
    function UpdateAsync(self, key: string, transform: (any, any) -> ...any): (any, any)
    function IncrementAsync(self, key: string, delta: number?): number
    function RemoveAsync(self, key: string): (any, any)
end

declare extern type Player with
    CharacterAdded: RBXScriptSignal
    CharacterRemoving: RBXScriptSignal
    function LoadCharacter(self): ()
end

declare extern type Humanoid with
    Died: RBXScriptSignal
    HealthChanged: RBXScriptSignal
    StateChanged: RBXScriptSignal
    StateEnabledChanged: RBXScriptSignal
    Running: RBXScriptSignal
    Seated: RBXScriptSignal
    Jumping: RBXScriptSignal
    FreeFalling: RBXScriptSignal
    PlatformStanding: RBXScriptSignal
    FallingDown: RBXScriptSignal
    GettingUp: RBXScriptSignal
    Ragdoll: RBXScriptSignal
    Climbing: RBXScriptSignal
    Swimming: RBXScriptSignal
    function TakeDamage(self, amount: number): ()
    function ChangeState(self, state: EnumHumanoidStateType): ()
    function GetState(self): EnumHumanoidStateType
    function SetStateEnabled(self, state: EnumHumanoidStateType, enabled: boolean): ()
    function GetStateEnabled(self, state: EnumHumanoidStateType): boolean
    function EquipTool(self, tool: Tool): ()
    function UnequipTools(self): ()
    function LoadAnimation(self, animation: Animation): AnimationTrack
end

declare extern type Tool with
    Activated: RBXScriptSignal
    Deactivated: RBXScriptSignal
    Equipped: RBXScriptSignal
    Unequipped: RBXScriptSignal
    function Activate(self): ()
end

declare extern type Animator with
    AnimationPlayed: RBXScriptSignal
    function LoadAnimation(self, animation: Animation): AnimationTrack
    function GetPlayingAnimationTracks(self): { AnimationTrack }
end

declare extern type AnimationController with
    function LoadAnimation(self, animation: Animation): AnimationTrack
end

declare extern type AnimationTrack with
    Stopped: RBXScriptSignal
    Ended: RBXScriptSignal
    DidLoop: RBXScriptSignal
    KeyframeReached: RBXScriptSignal
    function Play(self, fadeTime: number?, weight: number?, speed: number?): ()
    function Stop(self, fadeTime: number?): ()
    function AdjustSpeed(self, speed: number?): ()
    function AdjustWeight(self, weight: number?, fadeTime: number?): ()
    function GetMarkerReachedSignal(self, name: string): RBXScriptSignal
    function GetTimeOfKeyframe(self, name: string): number
end

declare extern type UserInputService with
    InputBegan: RBXScriptSignal
    InputChanged: RBXScriptSignal
    InputEnded: RBXScriptSignal
    GamepadConnected: RBXScriptSignal
    GamepadDisconnected: RBXScriptSignal
    function IsKeyDown(self, key: EnumKeyCode): boolean
    function IsMouseButtonPressed(self, button: EnumUserInputType): boolean
    function GetKeysPressed(self): { InputObject }
    function GetMouseButtonsPressed(self): { InputObject }
    function GetMouseLocation(self): Vector2
    function GetMouseDelta(self): Vector2
    function GetConnectedGamepads(self): { EnumUserInputType }
    function GetGamepadConnected(self, gamepad: EnumUserInputType): boolean
    function GetGamepadState(self, gamepad: EnumUserInputType): { InputObject }
    function IsGamepadButtonDown(self, gamepad: EnumUserInputType, button: EnumKeyCode): boolean
    function GetSupportedGamepadKeyCodes(self, gamepad: EnumUserInputType): { EnumKeyCode }
    function GamepadSupports(self, gamepad: EnumUserInputType, button: EnumKeyCode): boolean
    function GetNavigationGamepads(self): { EnumUserInputType }
    function GetFocusedTextBox(self): Instance?
end

declare extern type ContextActionService with
    function BindAction(self, name: string, callback: (string, EnumUserInputState, InputObject) -> any, createButton: boolean, ...: any): ()
    function BindActionAtPriority(self, name: string, callback: (string, EnumUserInputState, InputObject) -> any, createButton: boolean, priority: number, ...: any): ()
    function UnbindAction(self, name: string): ()
    function UnbindAllActions(self): ()
    function GetBoundActionInfo(self, name: string): { [string]: any }
    function GetAllBoundActionInfo(self): { [string]: any }
    function GetButton(self, name: string): Instance?
    function SetTitle(self, name: string, title: string): ()
    function SetDescription(self, name: string, description: string): ()
    function SetImage(self, name: string, image: string): ()
    function SetPosition(self, name: string, position: UDim2): ()
end

declare extern type InputAction with
    Pressed: RBXScriptSignal
    Released: RBXScriptSignal
    StateChanged: RBXScriptSignal
    function GetState(self): any
    function Fire(self, state: any): ()
end

declare extern type InputBinding with
    function Fire(self, state: any): ()
    function Recalibrate(self): ()
end

