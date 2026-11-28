// P5：把 Engine2D 稳定 C ABI 门面接到 Python 扩展。
// 只绑定 header-only C++ 门面（Eg2d::*），STL 不跨 DLL 边界；
// 失败时门面抛 std::runtime_error，pybind11 自动转成 Python RuntimeError。

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include "Engine2D/CAPI/Engine2DOperations.h"
#include "Engine2D/CAPI/Engine2DOperationsCpp.h"
#include "Engine2D/Geo/GeometryPrecision.h"

namespace py = pybind11;

namespace
{
    Eg2d::Paths toPaths(const std::vector<std::vector<std::pair<double, double>>>& raw)
    {
        Eg2d::Paths result;
        result.reserve(raw.size());
        for (const auto& loop : raw)
        {
            std::vector<Eg2d::Point> pts;
            pts.reserve(loop.size());
            for (const auto& p : loop)
            {
                pts.push_back({ p.first, p.second });
            }
            result.push_back(std::move(pts));
        }
        return result;
    }

    std::vector<std::vector<std::pair<double, double>>> toPairs(const Eg2d::Paths& paths)
    {
        std::vector<std::vector<std::pair<double, double>>> result;
        result.reserve(paths.size());
        for (const auto& loop : paths)
        {
            std::vector<std::pair<double, double>> pts;
            pts.reserve(loop.size());
            for (const auto& p : loop)
            {
                pts.emplace_back(p.x, p.y);
            }
            result.push_back(std::move(pts));
        }
        return result;
    }
}

void init_algorithms(py::module_& m)
{
    auto alg = m.def_submodule("algorithms", "Engine2D stable algorithm facade (L1 core)");

    alg.def("list_algorithms", []() {
        std::vector<py::dict> out;
        for (const auto& info : Eg2d::listAlgorithms())
        {
            py::dict d;
            d["id"] = info.id;
            d["name"] = info.name;
            d["version"] = info.version;
            d["precision_mm"] = info.precisionMm;
            d["pure"] = (info.flags & EG2D_ALGO_FLAG_PURE) != 0;
            d["cancellable"] = (info.flags & EG2D_ALGO_FLAG_CANCELLABLE) != 0;
            out.push_back(std::move(d));
        }
        return out;
    }, "Enumerate stable algorithms and their capabilities (discoverability)");

    alg.def("version", []() { return Eg2d_GetVersion(); }, "Packed semantic version of the stable facade");
    alg.def("abi_version", []() { return Eg2d_GetAbiVersion(); }, "ABI major version");
    alg.def("precision_mm", []() { return Eg::kEngine2DQuantizationMm; }, "Engine2D internal quantization step (mm)");

    alg.def("offset_paths", [](const std::vector<std::vector<std::pair<double, double>>>& raw,
                               double delta, int joinType, double miterLimit, double arcTolerance) {
        if (raw.empty())
        {
            return std::vector<std::vector<std::pair<double, double>>>{};
        }
        Eg2dOffsetParams p{};
        p.structSize = sizeof(p);
        p.delta = delta;
        p.joinType = joinType;
        p.miterLimit = miterLimit;
        p.arcTolerance = arcTolerance;

        // Python 侧一条路径 = 一个闭合环；多环场景由调用方多次调用并自行组合。
        Eg2d::PathSet src = Eg2d::PathSet::fromPoints(toPaths(raw).front());
        Eg2d::PathSet out = Eg2d::offset(src, p);
        return toPairs(out.toPaths());
    }, py::arg("points"), py::arg("delta"),
       py::arg("join_type") = static_cast<int>(EG2D_JOIN_ROUND),
       py::arg("miter_limit") = 2.0,
       py::arg("arc_tolerance") = 0.05,
       "Offset a closed polyline; coordinates and delta are in millimetres");

    alg.def("boolean_paths", [](const std::vector<std::vector<std::pair<double, double>>>& subject,
                                const std::vector<std::vector<std::pair<double, double>>>& clip,
                                int op, int fillRule) {
        if (subject.empty() || clip.empty())
        {
            return std::vector<std::vector<std::pair<double, double>>>{};
        }
        Eg2dBoolParams p{};
        p.structSize = sizeof(p);
        p.op = op;
        p.fillRule = fillRule;

        Eg2d::PathSet a = Eg2d::PathSet::fromPoints(toPaths(subject).front());
        Eg2d::PathSet b = Eg2d::PathSet::fromPoints(toPaths(clip).front());
        Eg2d::PathSet out = Eg2d::booleanOp(a, b, p);
        return toPairs(out.toPaths());
    }, py::arg("subject"), py::arg("clip"),
       py::arg("op") = static_cast<int>(EG2D_BOOL_UNION),
       py::arg("fill_rule") = static_cast<int>(EG2D_FILL_NONZERO),
       "Boolean operation on two closed polylines (mm)");

    alg.def("fill_paths", [](const std::vector<std::vector<std::pair<double, double>>>& raw,
                             double spacing, double angleDeg, int fillType, int fillDirection,
                             unsigned precision, double margin, double kerf, int crossFill) {
        if (raw.empty())
        {
            return std::vector<std::vector<std::pair<double, double>>>{};
        }
        Eg2dFillParams p{};
        p.structSize = sizeof(p);
        p.spacing = spacing;
        p.angleDeg = angleDeg;
        p.fillType = fillType;
        p.fillDirection = fillDirection;
        p.precision = precision;
        p.margin = margin;
        p.kerf = kerf;
        p.crossFill = crossFill;

        Eg2d::PathSet src = Eg2d::PathSet::fromPoints(toPaths(raw).front());
        return toPairs(Eg2d::fill(src, p).toPaths());
    }, py::arg("contours"), py::arg("spacing"), py::arg("angle_deg") = 0.0,
       py::arg("fill_type") = static_cast<int>(EG2D_FILL_L2R),
       py::arg("fill_direction") = static_cast<int>(EG2D_FILL_B2T),
       py::arg("precision") = 1000u,
       py::arg("margin") = 0.0, py::arg("kerf") = 0.0, py::arg("cross_fill") = 0,
       "Line-fill a closed contour; returns open scanline segments (mm)");

    alg.def("array_paths", [](const std::vector<std::vector<std::pair<double, double>>>& raw,
                              int type, int rows, int cols, double rowSpacing, double colSpacing,
                              int count, double angle, double radius) {
        if (raw.empty())
        {
            return std::vector<std::vector<std::pair<double, double>>>{};
        }
        Eg2dArrayParams p{};
        p.structSize = sizeof(p);
        p.type = type;
        p.rows = rows;
        p.cols = cols;
        p.rowSpacing = rowSpacing;
        p.colSpacing = colSpacing;
        p.count = count;
        p.angle = angle;
        p.radius = radius;

        Eg2d::PathSet src = Eg2d::PathSet::fromPoints(toPaths(raw).front());
        return toPairs(Eg2d::arrayOp(src, p).toPaths());
    }, py::arg("contours"), py::arg("type") = static_cast<int>(EG2D_ARRAY_RECTANGULAR),
       py::arg("rows") = 3, py::arg("cols") = 3,
       py::arg("row_spacing") = 10.0, py::arg("col_spacing") = 10.0,
       py::arg("count") = 6, py::arg("angle") = 360.0, py::arg("radius") = 50.0,
       "Array a closed contour; returns the generated loops (mm)");

    // 常量导出，避免调用方硬编码魔法数字。
    alg.attr("JOIN_ROUND") = static_cast<int>(EG2D_JOIN_ROUND);
    alg.attr("JOIN_SQUARE") = static_cast<int>(EG2D_JOIN_SQUARE);
    alg.attr("JOIN_MITER") = static_cast<int>(EG2D_JOIN_MITER);
    alg.attr("BOOL_UNION") = static_cast<int>(EG2D_BOOL_UNION);
    alg.attr("BOOL_INTERSECTION") = static_cast<int>(EG2D_BOOL_INTERSECTION);
    alg.attr("BOOL_DIFFERENCE") = static_cast<int>(EG2D_BOOL_DIFFERENCE);
    alg.attr("BOOL_XOR") = static_cast<int>(EG2D_BOOL_XOR);
    alg.attr("FILL_NONZERO") = static_cast<int>(EG2D_FILL_NONZERO);
    alg.attr("FILL_EVENODD") = static_cast<int>(EG2D_FILL_EVENODD);
    alg.attr("FILL_L2R") = static_cast<int>(EG2D_FILL_L2R);
    alg.attr("FILL_BOW") = static_cast<int>(EG2D_FILL_BOW);
    alg.attr("FILL_R2L") = static_cast<int>(EG2D_FILL_R2L);
    alg.attr("FILL_BI") = static_cast<int>(EG2D_FILL_BI);
    alg.attr("ARRAY_RECTANGULAR") = static_cast<int>(EG2D_ARRAY_RECTANGULAR);
    alg.attr("ARRAY_CIRCULAR") = static_cast<int>(EG2D_ARRAY_CIRCULAR);
}
