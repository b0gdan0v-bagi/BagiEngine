// The fragment stage of a depth-only pipeline: SDL refuses a pipeline without one. It reads and writes nothing. A descriptor needs a
// vertex entry, so vsMain is a stand-in that no backend takes.

[shader("vertex")]
float4 vsMain() : SV_Position {
    return float4(0.0);
}

[shader("fragment")]
void fsMain() {}
