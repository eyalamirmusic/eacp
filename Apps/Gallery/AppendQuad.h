#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>
#include <type_traits>

namespace eacp::Gallery
{
// A quad as two triangles, a-b-c and a-c-d, both wound the way the corners run.
template <typename Vertex>
void appendQuad(Vector<Vertex>& out,
                const std::type_identity_t<Vertex>& a,
                const std::type_identity_t<Vertex>& b,
                const std::type_identity_t<Vertex>& c,
                const std::type_identity_t<Vertex>& d)
{
    out.add(a);
    out.add(b);
    out.add(c);
    out.add(a);
    out.add(c);
    out.add(d);
}

// The same two triangles, indexed: the four corners once each, six indices.
template <typename Vertex>
void appendQuad(Vector<Vertex>& vertices,
                Vector<std::uint32_t>& indices,
                const std::type_identity_t<Vertex>& a,
                const std::type_identity_t<Vertex>& b,
                const std::type_identity_t<Vertex>& c,
                const std::type_identity_t<Vertex>& d)
{
    auto base = (std::uint32_t) vertices.size();

    vertices.add(a);
    vertices.add(b);
    vertices.add(c);
    vertices.add(d);

    indices.add({base, base + 1, base + 2, base, base + 2, base + 3});
}
} // namespace eacp::Gallery
