// The reflection of the probe document types. The .gen.hpp defines functions outside a class template, so one executable holds one copy, and it lives here
// rather than in a test: the tests that use the types include editor headers and are left out of a build without the editor, while EditableConfigsTest is not.

#include <Generated/ReflectedConfigDocumentTypes.gen.hpp>
