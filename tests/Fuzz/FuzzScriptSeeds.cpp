#include <Fuzz/FuzzScriptCallInput.h>
#include <Fuzz/FuzzSeeds.h>

namespace BECore::Fuzz {

    namespace {

        using ScriptCallInput::Object;
        using ScriptCallInput::Op;
        using ScriptCallInput::Writer;

        constexpr const char* kScriptCallFolder = "script_call";

        constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
        constexpr float kNanFloat = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr double kDoubleInfinity = std::numeric_limits<double>::infinity();

        // The handles an operation names are those obtained before it, in the order of the operations that gave them

        /// Reads and writes of the state by path and by id, its child objects, and writes it refuses
        Vector<uint8_t> MakeProperties() {
            Writer writer;
            writer.Begin(Op::Root).Name("probe");
            writer.Begin(Op::Set).Handle(0).Name("text").Text("a text");
            writer.Begin(Op::Set).Handle(0).Name("i32").Value(std::numeric_limits<int64_t>::max());
            writer.Begin(Op::Set).Handle(0).Name("u64").Value(std::numeric_limits<uint64_t>::max());
            writer.Begin(Op::Set).Handle(0).Name("f32").Value(1e300);
            writer.Begin(Op::Set).Handle(0).Name("f64").Value(kNan);
            writer.Begin(Op::Set).Handle(0).Name("name").Text("nope");
            writer.Begin(Op::Set).Handle(0).Name("mode").Text("On");
            writer.Begin(Op::Set).Handle(0).Name("leaves[9].id").Value(int64_t{1});
            writer.Begin(Op::Set).Handle(0).Name("leaves[1].label").Text("a text");
            writer.Begin(Op::Get).Handle(0).Name("leaf");    // handle 1
            writer.Begin(Op::Child).Handle(0).Name("tree");  // handle 2
            writer.Begin(Op::Get).Handle(1).Name("leaf.id");
            writer.Begin(Op::Get).Handle(0).Name("leaf..id");
            writer.Begin(Op::Get).Handle(0).Name("numbers");
            writer.Begin(Op::ResolveProperty).Handle(0).Name("u8");  // property 0
            writer.Begin(Op::SetById).Handle(0).Byte(0).Value(int64_t{300});
            writer.Begin(Op::SetById).Handle(1).Byte(0).Value(int64_t{3});
            writer.Begin(Op::GetById).Handle(0).Byte(0);
            writer.Begin(Op::GetById).Handle(2).Byte(ScriptCallInput::kForgedFrom);
            writer.Begin(Op::TypeOf).Handle(ScriptCallInput::kForgedFrom).Byte(7).Byte(1);
            return writer.bytes;
        }

        /// Math values whole and by member, ranges, `readonly` and `hidden`, and the methods over math values
        Vector<uint8_t> MakeMath() {
            Writer writer;
            writer.Begin(Op::Root).Name("math");
            writer.Begin(Op::Set).Handle(0).Name("planar").Value(Vec2{1.0f, 2.0f});
            writer.Begin(Op::Set).Handle(0).Name("planar.x").Value(kNan);
            writer.Begin(Op::Set).Handle(0).Name("spot").Value(Vec3{1.0f, kNanFloat, kInfinity});
            writer.Begin(Op::Set).Handle(0).Name("bounded").Value(Vec3{1.0f, 2.0f, 11.0f});
            writer.Begin(Op::Set).Handle(0).Name("tint").Value(Color{1, 2, 3, 4});
            writer.Begin(Op::Set).Handle(0).Name("spot").Value(Vec2{});
            writer.Begin(Op::Set).Handle(0).Name("ratio").Value(100.0);
            writer.Begin(Op::Set).Handle(0).Name("serial").Value(int64_t{1});
            writer.Begin(Op::Set).Handle(0).Name("secret").Value(int64_t{2});
            writer.Begin(Op::Set).Handle(0).Name("frozen.id").Value(int64_t{2});
            writer.Begin(Op::Child).Handle(0).Name("frozen");     // handle 1
            writer.Begin(Op::Child).Handle(0).Name("concealed");  // handle 2
            writer.Begin(Op::Set).Handle(1).Name("id").Value(int64_t{2});
            writer.Begin(Op::Set).Handle(2).Name("label").Text("a text");
            writer.Begin(Op::Get).Handle(0).Name("tint.r");
            writer.Begin(Op::Call).Handle(0).Name("Sum").Byte(2).Value(Vec3{1.0f, 2.0f, 3.0f}).Value(Vec3{4.0f, 5.0f, 6.0f});
            writer.Begin(Op::Call).Handle(0).Name("Sum").Byte(2).Value(Vec3{}).Value(Vec3{kInfinity, 0.0f, 0.0f});
            writer.Begin(Op::Call).Handle(0).Name("Area").Byte(1).Value(Rect{1.0f, 2.0f, 3.0f, 4.0f});
            writer.Begin(Op::Call).Handle(0).Name("Area").Byte(2).Value(Rect{}).Value(Quat{0.0f, 0.0f, 0.0f, kNanFloat});
            writer.Begin(Op::Call).Handle(0).Name("Cell").Byte(1).Value(IVec2{-1, std::numeric_limits<int32_t>::min()});
            writer.Begin(Op::Call).Handle(0).Name("Tint").Byte(1).Value(Vec4{});
            writer.Begin(Op::Call).Handle(0).Name("Name").Byte(1).Text("nope");
            writer.Begin(Op::Set).Handle(0).Name("precise").Value(Vec3d{1e300, -1e300, 0.1});
            writer.Begin(Op::Set).Handle(0).Name("precise").Value(Vec3d{kNan, kDoubleInfinity, 1.0});
            writer.Begin(Op::Set).Handle(0).Name("precise").Value(Vec3{});
            writer.Begin(Op::Set).Handle(0).Name("spot").Value(Vec3d{});
            writer.Begin(Op::Set).Handle(0).Name("precise.z").Value(1e300);
            writer.Begin(Op::Get).Handle(0).Name("precise");
            writer.Begin(Op::Call).Handle(0).Name("SumPrecise").Byte(2).Value(Vec3d{1e300, 2.0, 3.0}).Value(Vec3d{4.0, 5.0, 6.0});
            writer.Begin(Op::Call).Handle(0).Name("SumPrecise").Byte(2).Value(Vec3d{}).Value(Vec3d{kDoubleInfinity, kNan, 0.0});
            writer.Begin(Op::Call).Handle(0).Name("Count").Byte(0);
            return writer.bytes;
        }

        /// Every method of the calls object, with arguments that fit and that do not
        Vector<uint8_t> MakeCalls() {
            Writer writer;
            writer.Begin(Op::Root).Name("calls");
            writer.Begin(Op::Call).Handle(0).Name("Scalars").Byte(8);
            writer.Value(true).Value(int64_t{-128}).Value(uint64_t{65535}).Value(std::numeric_limits<int64_t>::min());
            writer.Value(std::numeric_limits<uint64_t>::max()).Value(1e300).Value(kNan).Text("On");
            writer.Begin(Op::Call).Handle(0).Name("Echo").Byte(2).Text("a text").Text("Auto");
            writer.Begin(Op::Call).Handle(0).Name("Echo").Byte(2).Text("a text").Text("nope");
            writer.Begin(Op::Call).Handle(0).Name("Maybe").Byte(0);
            writer.Begin(Op::Call).Handle(0).Name("Maybe").Byte(1).Value(std::monostate{});
            writer.Begin(Op::Call).Handle(0).Name("Maybe").Byte(2).Value(int64_t{1}).Value(int64_t{2});
            writer.Begin(Op::Call).Handle(0).Name("Total").Byte(1).HandleValue(0);
            writer.Begin(Op::Call).Handle(0).Name("Leaf").Byte(0);
            writer.Begin(Op::Call).Handle(0).Name("Self").Byte(0);
            writer.Begin(Op::Call).Handle(0).Name("Touch").Byte(0);
            writer.Begin(Op::Call).Handle(0).Name("nope").Byte(0);
            writer.Begin(Op::Get).Handle(0).Name("last");
            return writer.bytes;
        }

        /// Structs, lists and links as arguments: a struct, a list of them, a tree that holds itself, and what a call refuses
        Vector<uint8_t> MakeComposite() {
            Writer writer;
            writer.Begin(Op::Root).Name("calls");
            writer.Begin(Op::Table).Byte(3).Name("id").Value(int64_t{1}).Name("weight").Value(2.0).Name("label").Text("a text");  // table 0
            writer.Begin(Op::Table).Byte(2).Name("").Value(ScriptTable{0}).Name("").Value(ScriptTable{0});                        // table 1
            writer.Begin(Op::Table).Byte(3).Name("").Value(int64_t{1}).Name("").Value(int64_t{2}).Name("").Value(int64_t{3});     // table 2
            writer.Begin(Op::Table).Byte(2).Name("id").Value(int64_t{4}).Name("children").Value(ScriptTable{4});                  // table 3
            writer.Begin(Op::Table).Byte(1).Name("").Value(ScriptTable{3});                                                       // table 4
            writer.Begin(Op::Table).Byte(2).Name("").Value(NodeId{1}).Name("").Value(NodeId{2});                                  // table 5
            writer.Begin(Op::Call).Handle(0).Name("Total").Byte(1).Value(ScriptTable{2});
            writer.Begin(Op::Call).Handle(0).Name("Total").Byte(1).Value(ScriptTable{0});
            writer.Begin(Op::Call).Handle(0).Name("Leaf").Byte(2).Value(ScriptTable{0}).Value(ScriptTable{0});
            writer.Begin(Op::Call).Handle(0).Name("Leaf").Byte(2).Value(ScriptTable{0}).Value(ScriptTable{3});
            writer.Begin(Op::Call).Handle(0).Name("Leaves").Byte(1).Value(ScriptTable{1});
            writer.Begin(Op::Call).Handle(0).Name("Leaves").Byte(2).Value(ScriptTable{1}).Value(ScriptTable{3});
            writer.Begin(Op::Call).Handle(0).Name("Collect").Byte(1).Value(ScriptTable{1});
            writer.Begin(Op::Call).Handle(0).Name("Follow").Byte(2).Value(NodeId{1}).Value(ScriptTable{5});
            writer.Begin(Op::Call).Handle(0).Name("Follow").Byte(3).Value(NodeId{3}).Value(ScriptTable{5}).HandleValue(0);
            return writer.bytes;
        }

        /// Handles that end: a detach, a followed object that dies and one that ends its handle when told of a write
        Vector<uint8_t> MakeLifetimes() {
            Writer writer;
            writer.Begin(Op::Attach).Byte(static_cast<uint8_t>(Object::Probe));   // handle 0
            writer.Begin(Op::Follow).Byte(static_cast<uint8_t>(Object::Script));  // handle 1, followed 0
            writer.Begin(Op::Follow).Byte(static_cast<uint8_t>(Object::Probe));   // handle 2, followed 1
            writer.Begin(Op::Child).Handle(1).Name("frozen");                     // handle 3
            writer.Begin(Op::Child).Handle(2).Name("leaf");                       // handle 4
            writer.Begin(Op::Set).Handle(4).Name("id").Value(int64_t{5});
            writer.Begin(Op::Gone).Byte(0);
            writer.Begin(Op::Get).Handle(3).Name("id");
            writer.Begin(Op::Gone).Byte(0);
            writer.Begin(Op::Get).Handle(3).Name("id");
            writer.Begin(Op::DetachOnWrite).Byte(1);
            writer.Begin(Op::Set).Handle(4).Name("id").Value(int64_t{6});
            writer.Begin(Op::Get).Handle(4).Name("id");
            writer.Begin(Op::Root).Name("probe");  // handle 5
            writer.Begin(Op::Child).Handle(5).Name("leaf");
            writer.Begin(Op::Detach).Handle(5);
            writer.Begin(Op::Root).Name("probe");
            writer.Begin(Op::Get).Handle(6).Name("id");
            writer.Begin(Op::Detach).Handle(0);
            writer.Begin(Op::Detach).Handle(0);
            return writer.bytes;
        }

    }  // namespace

    void AddScriptSeeds(Vector<FuzzSeedFile>& seeds) {
        seeds.push_back({kScriptCallFolder, "properties.bin", MakeProperties()});
        seeds.push_back({kScriptCallFolder, "math.bin", MakeMath()});
        seeds.push_back({kScriptCallFolder, "calls.bin", MakeCalls()});
        seeds.push_back({kScriptCallFolder, "lifetimes.bin", MakeLifetimes()});
        seeds.push_back({kScriptCallFolder, "composite.bin", MakeComposite()});
    }

}  // namespace BECore::Fuzz
