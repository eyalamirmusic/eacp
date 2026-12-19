#include "BackdropKernels.h"

namespace eacp::GPUWidgets
{
BackdropScanKernel::BackdropScanKernel()
{
    compile();
}

void BackdropScanKernel::define()
{
    auto item = threadId();
    auto path = pathAt(item);

    auto shape = recordShape(path);

    auto cellBase = var(toUInt(shape.x()));
    auto height = var(toUInt(shape.z()));
    auto tilesWide = var(tilesWideOf(toUInt(shape.y())));
    auto row = var(item - toUInt(pathStarts[path]));

    auto running = var(0u);
    auto column = var(0u);

    loop(column < tilesWide.get(),
         [&]
         {
             auto cell = cellBase.get() + column.get() * height.get() + row.get();

             running += cells.load(cell);
             write(cells, cell, running.get());

             column += 1u;
         });
}
} // namespace eacp::GPUWidgets
