// Miune — umbrella header: the backend-agnostic core and the expression-tree
// DSL. Backends are included separately:
//   <miune/app.hpp>                         App, a window
//   <miune/backend/offscreen.hpp>           pictures without a window
//   <miune/backend/vulkan/vulkan_canvas.hpp> Vulkan canvas
#pragma once

#include "miune/version.hpp"

#include "miune/core/arguments.hpp"
#include "miune/core/section_thread.hpp"
#include "miune/core/canvas.hpp"
#include "miune/core/checkbox.hpp"
#include "miune/core/choice.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/cursor.hpp"
#include "miune/core/dialog.hpp"
#include "miune/core/draw_scope.hpp"
#include "miune/core/section_coroutine.hpp"
#include "miune/core/element.hpp"
#include "miune/core/geometry.hpp"
#include "miune/core/key.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/menu.hpp"
#include "miune/core/menu_item.hpp"
#include "miune/core/mesh.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/plot.hpp"
#include "miune/core/png.hpp"
#include "miune/core/pointer.hpp"
#include "miune/core/cross_thread_state.hpp"
#include "miune/core/state.hpp"
#include "miune/core/keep.hpp"
#include "miune/core/stroke.hpp"
#include "miune/core/grid.hpp"
#include "miune/core/number_field.hpp"
#include "miune/core/side_panel.hpp"
#include "miune/core/table.hpp"
#include "miune/core/text_lines.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/utf8.hpp"
#include "miune/core/widgets.hpp"
