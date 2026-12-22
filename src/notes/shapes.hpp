#pragma once

#include "rasterizer.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace inkcanvas {

// Save only the narrow strips crossed by a shape. Capture every strip
// before painting so overlapping segments always restore the original page.
class ShapeUnderlay {
    std::vector<RectI> patches;
    std::vector<uint8_t> pixels;

public:
    void clear() {
        patches.clear();
        pixels.clear();
    }

    void capture(const Surface8& surface, RectI r) {
        r = r.clipped(surface.width, surface.height);
        if (r.empty()) return;
        patches.push_back(r);
        size_t offset = pixels.size();
        pixels.resize(offset + size_t(r.width()) * r.height());
        for (int y = r.y0; y < r.y1; ++y) {
            std::memcpy(pixels.data() + offset, surface.pixels.data() + size_t(y)*surface.width + r.x0,
                        r.width());
            offset += r.width();
        }
    }

    void capture(const Surface8& surface, const Stroke& s, const Camera& cam) {
        if (s.points.empty()) return;
        const int pad = int(std::ceil(strokePointRadius(s, s.points.front(), cam.zoom))) + 3;
        Vec2 a = cam.worldToScreen(s.points.front().x, s.points.front().y);
        for (size_t i = 1; i < s.points.size(); ++i) {
            auto b = cam.worldToScreen(s.points[i].x, s.points[i].y);
            auto delta = b - a;
            int steps = 1 + int(std::min(std::abs(delta.x), std::abs(delta.y)) / 12);
            Vec2 from = a;
            for (int k = 1; k <= steps; ++k) {
                Vec2 to = a + delta * (float(k) / steps);
                RectI box;
                box.include(int(from.x), int(from.y));
                box.include(int(to.x), int(to.y));
                capture(surface, box.expanded(pad));
                from = to;
            }
            a = b;
        }
    }

    void restore(Surface8& surface) {
        size_t offset = 0;
        for (auto r : patches)
            for (int y = r.y0; y < r.y1; ++y) {
                std::memcpy(surface.pixels.data() + size_t(y)*surface.width + r.x0,
                            pixels.data() + offset, r.width());
                offset += r.width();
            }
        clear();
    }
};

class ShapeBuilder {
public:
    static void build(ShapeKind kind, Vec2 originScreen, Vec2 endScreen,
                      const Camera& cam, bool livePreview, std::vector<StrokePoint>& out) {
        out.clear();
        auto append = [&](Vec2 s) {
            Vec2 w = cam.screenToWorld(s.x, s.y);
            out.push_back({w.x, w.y, 2048, 0});
        };

        Vec2 delta = endScreen - originScreen;
        float dist = delta.length();
        if (dist < 3.0f) return;

        switch (kind) {
            case ShapeKind::Line: {
                append(originScreen);
                append(endScreen);
                break;
            }
            case ShapeKind::Arrow: {
                append(originScreen);
                append(endScreen);
                // Scale the arrowhead with the line, within 16 to 42 px.
                float headLen = std::clamp(dist * 0.22f, 16.0f, 42.0f);
                Vec2 dir = delta / dist;
                Vec2 perp{-dir.y, dir.x};
                Vec2 base = endScreen - dir * headLen;
                Vec2 left = base + perp * (headLen * 0.45f);
                Vec2 right = base - perp * (headLen * 0.45f);
                append(left);
                append(endScreen);
                append(right);
                break;
            }
            case ShapeKind::Rect: {
                float x0 = std::min(originScreen.x, endScreen.x);
                float y0 = std::min(originScreen.y, endScreen.y);
                float x1 = std::max(originScreen.x, endScreen.x);
                float y1 = std::max(originScreen.y, endScreen.y);
                append({x0, y0});
                append({x1, y0});
                append({x1, y1});
                append({x0, y1});
                append({x0, y0});
                break;
            }
            case ShapeKind::Circle: {
                int n = livePreview
                    ? 48
                    : std::clamp(int(std::ceil(5.0f * std::sqrt(dist * Camera::kMaxZoom / cam.zoom))), 32, 1024);
                out.reserve(size_t(n + 1));
                for (int i = 0; i < n; ++i) {
                    float a = 6.283185307f * float(i) / float(n);
                    append(originScreen + Vec2{std::cos(a), std::sin(a)} * dist);
                }
                if (!out.empty()) out.push_back(out.front());
                break;
            }
            case ShapeKind::Triangle: {
                float x0 = std::min(originScreen.x, endScreen.x);
                float y0 = std::min(originScreen.y, endScreen.y);
                float x1 = std::max(originScreen.x, endScreen.x);
                float y1 = std::max(originScreen.y, endScreen.y);
                float midX = (x0 + x1) * 0.5f;
                append({midX, y0});
                append({x1, y1});
                append({x0, y1});
                append({midX, y0});
                break;
            }
            case ShapeKind::Axes: {
                // Put the origin at the lower-left of the drag rectangle.
                float x0 = std::min(originScreen.x, endScreen.x);
                float y0 = std::min(originScreen.y, endScreen.y);
                float x1 = std::max(originScreen.x, endScreen.x);
                float y1 = std::max(originScreen.y, endScreen.y);
                float w = x1 - x0;
                float h = y1 - y0;
                if (w < 12.0f || h < 12.0f) return;
                float head = std::clamp(std::min(w, h) * 0.12f, 12.0f, 26.0f);
                // Y-axis, from the top arrow down to the origin
                append({x0 - head * 0.45f, y0 + head});
                append({x0, y0});
                append({x0 + head * 0.45f, y0 + head});
                append({x0, y0});
                append({x0, y1});
                // X-axis, from the origin to the right arrow
                append({x1, y1});
                append({x1 - head, y1 - head * 0.45f});
                append({x1, y1});
                append({x1 - head, y1 + head * 0.45f});
                break;
            }
        }
    }
};

struct SnapResult {
    bool matched = false;
    ShapeKind kind = ShapeKind::Line;
    const char* label = "";
    std::vector<StrokePoint> points;
};

// Match held strokes to a line, circle, triangle or rectangle.
// Use double trig: atan2f pulls in GLIBC_2.43 with GCC 15 on ARMhf.
class ShapeSnapper {
public:
    static SnapResult trySnap(const std::vector<StrokePoint>& raw, float zoom = 1.0f) {
        SnapResult none;
        if (raw.size() < 8) return none;

        const double z = (std::isfinite(zoom) && zoom > 0.2f) ? double(zoom) : 0.2;
        const double invZ = 1.0 / z;

        double minX = double(raw[0].x), maxX = minX;
        double minY = double(raw[0].y), maxY = minY;
        if (!std::isfinite(minX) || !std::isfinite(minY)) return none;

        double pathLen = 0.0;
        uint64_t pressureSum = raw[0].pressure;
        for (size_t i = 1; i < raw.size(); ++i) {
            const double x = double(raw[i].x);
            const double y = double(raw[i].y);
            if (!std::isfinite(x) || !std::isfinite(y)) return none;
            if (x < minX) minX = x;
            if (x > maxX) maxX = x;
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
            const double dx = x - double(raw[i - 1].x);
            const double dy = y - double(raw[i - 1].y);
            pathLen += std::sqrt(dx * dx + dy * dy);
            pressureSum += raw[i].pressure;
        }

        if (!std::isfinite(pathLen) || pathLen < 45.0 * invZ) return none;

        const double w = maxX - minX;
        const double h = maxY - minY;
        const double maxDim = std::max(w, h);
        const double minDim = std::min(w, h);
        const uint16_t avgPressure = uint16_t(std::clamp<uint64_t>(pressureSum / raw.size(), 1, 4095));

        // Check for a straight line before looking for a loop.
        const double startX = double(raw.front().x);
        const double startY = double(raw.front().y);
        const double endX = double(raw.back().x);
        const double endY = double(raw.back().y);
        const double chordDx = endX - startX;
        const double chordDy = endY - startY;
        const double chordLen = std::sqrt(chordDx * chordDx + chordDy * chordDy);

        if (pathLen >= 75.0 * invZ && chordLen > 1e-4 && chordLen >= 0.90 * pathLen) {
            const double maxAllowedDev = std::max(8.0 * invZ, 0.06 * chordLen);
            double maxDev = 0.0;
            for (const auto& p : raw) {
                const double d = pointToSegmentDist(double(p.x), double(p.y),
                                                    startX, startY, endX, endY);
                if (d > maxDev) maxDev = d;
            }
            if (maxDev < maxAllowedDev) {
                StrokePoint p0 = raw.front();
                StrokePoint p1 = raw.back();
                p0.dt_ms = 0;
                p1.dt_ms = 0;

                // Snap near-horizontal and near-vertical lines within 5 degrees.
                constexpr double kTan5Deg = 0.08748866352592401; // tan(5 deg)
                if (std::abs(chordDy) <= std::abs(chordDx) * kTan5Deg) {
                    p1.y = p0.y;
                } else if (std::abs(chordDx) <= std::abs(chordDy) * kTan5Deg) {
                    p1.x = p0.x;
                }

                SnapResult res;
                res.matched = true;
                res.kind = ShapeKind::Line;
                res.label = "Line";
                res.points = {p0, p1};
                return res;
            }
        }

        const double closeThresh = std::max(36.0 * invZ, 0.22 * maxDim);
        if (chordLen >= closeThresh || pathLen < 140.0 * invZ || minDim < 24.0 * invZ) {
            return none;
        }

        // Weight the center by arc length so samples from the final pause don't pull it off-center.
        double cx = 0.0, cy = 0.0, weightSum = 0.0;
        for (size_t i = 1; i < raw.size(); ++i) {
            const double x0 = double(raw[i - 1].x), y0 = double(raw[i - 1].y);
            const double x1 = double(raw[i].x), y1 = double(raw[i].y);
            const double ds = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
            if (ds > 1e-6) {
                cx += 0.5 * (x0 + x1) * ds;
                cy += 0.5 * (y0 + y1) * ds;
                weightSum += ds;
            }
        }
        if (weightSum <= 1e-6) return none;
        cx /= weightSum;
        cy /= weightSum;

        bool isCircle = false;
        double circleR = 0.0;
        double circleCv = 1.0;
        {
            double meanR = 0.0;
            for (size_t i = 1; i < raw.size(); ++i) {
                const double x0 = double(raw[i - 1].x), y0 = double(raw[i - 1].y);
                const double x1 = double(raw[i].x), y1 = double(raw[i].y);
                const double ds = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
                if (ds > 1e-6) {
                    const double mx = 0.5 * (x0 + x1) - cx;
                    const double my = 0.5 * (y0 + y1) - cy;
                    meanR += std::sqrt(mx * mx + my * my) * ds;
                }
            }
            meanR /= weightSum;

            if (meanR > 1e-4) {
                double varR = 0.0;
                for (size_t i = 1; i < raw.size(); ++i) {
                    const double x0 = double(raw[i - 1].x), y0 = double(raw[i - 1].y);
                    const double x1 = double(raw[i].x), y1 = double(raw[i].y);
                    const double ds = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
                    if (ds > 1e-6) {
                        const double mx = 0.5 * (x0 + x1) - cx;
                        const double my = 0.5 * (y0 + y1) - cy;
                        const double dr = std::sqrt(mx * mx + my * my) - meanR;
                        varR += dr * dr * ds;
                    }
                }
                const double stdR = std::sqrt(std::max(0.0, varR / weightSum));
                circleCv = stdR / meanR;

                constexpr double kPi = 3.14159265358979323846;
                constexpr double kTwoPi = 6.28318530717958647692;
                constexpr double kMinSweep = 300.0 * (kPi / 180.0);
                constexpr double kMaxSweep = 460.0 * (kPi / 180.0);

                double prevA = std::atan2(double(raw[0].y) - cy, double(raw[0].x) - cx);
                double totalSweep = 0.0;
                for (size_t i = 1; i < raw.size(); ++i) {
                    const double dx = double(raw[i].x) - cx;
                    const double dy = double(raw[i].y) - cy;
                    if (dx * dx + dy * dy < 1e-6) continue;
                    const double a = std::atan2(dy, dx);
                    double da = a - prevA;
                    if (da > kPi) da -= kTwoPi;
                    else if (da < -kPi) da += kTwoPi;
                    totalSweep += da;
                    prevA = a;
                }

                const double absSweep = std::abs(totalSweep);
                if (circleCv < 0.14 && absSweep >= kMinSweep && absSweep <= kMaxSweep) {
                    isCircle = true;
                    circleR = meanR;
                }
            }
        }

        // Simplify the loop with RDP before fitting a triangle or rectangle.
        SnapResult polyRes;
        double polyRmsNorm = 1e9;
        {
            struct Pt2 { double x, y; };

            // Start farthest from the center, where a corner is likely.
            size_t startIdx = 0;
            double bestDist2 = -1.0;
            for (size_t i = 0; i < raw.size(); ++i) {
                const double dx = double(raw[i].x) - cx;
                const double dy = double(raw[i].y) - cy;
                const double d2 = dx * dx + dy * dy;
                if (d2 > bestDist2) {
                    bestDist2 = d2;
                    startIdx = i;
                }
            }

            std::vector<Pt2> loop;
            loop.reserve(raw.size() + 1);
            auto pushDedup = [&](double x, double y) {
                if (!loop.empty()) {
                    const double dx = x - loop.back().x;
                    const double dy = y - loop.back().y;
                    if (dx * dx + dy * dy < 1e-4) return;
                }
                loop.push_back({x, y});
            };
            for (size_t k = 0; k < raw.size(); ++k) {
                const size_t idx = (startIdx + k) % raw.size();
                pushDedup(double(raw[idx].x), double(raw[idx].y));
            }
            if (loop.size() >= 3) {
                // Split at the farthest vertex so RDP has distinct endpoints on both halves.
                size_t farIdx = 1;
                double maxD2 = -1.0;
                for (size_t i = 1; i < loop.size(); ++i) {
                    const double dx = loop[i].x - loop[0].x;
                    const double dy = loop[i].y - loop[0].y;
                    const double d2 = dx * dx + dy * dy;
                    if (d2 > maxD2) {
                        maxD2 = d2;
                        farIdx = i;
                    }
                }

                const double eps = 0.07 * maxDim;
                std::vector<Pt2> halfA(loop.begin(), loop.begin() + ptrdiff_t(farIdx + 1));
                std::vector<Pt2> halfB(loop.begin() + ptrdiff_t(farIdx), loop.end());
                halfB.push_back(loop[0]);

                std::vector<Pt2> simpA, simpB;
                rdpSimplify(halfA, eps, simpA);
                rdpSimplify(halfB, eps, simpB);

                std::vector<Pt2> verts;
                verts.reserve(simpA.size() + simpB.size());
                for (const auto& p : simpA) verts.push_back(p);
                for (size_t i = 1; i + 1 < simpB.size(); ++i) verts.push_back(simpB[i]);

                constexpr double kPi = 3.14159265358979323846;
                constexpr double kCollinearThresh = 158.0 * (kPi / 180.0);
                const double minEdgeLen = 0.12 * maxDim;

                bool changed = true;
                while (changed && verts.size() > 3) {
                    changed = false;
                    // Drop the flattest near-collinear corner first.
                    size_t bestIdx = verts.size();
                    double bestAngle = kCollinearThresh;
                    for (size_t i = 0; i < verts.size(); ++i) {
                        const Pt2& prev = verts[(i + verts.size() - 1) % verts.size()];
                        const Pt2& curr = verts[i];
                        const Pt2& next = verts[(i + 1) % verts.size()];
                        const double ang = interiorAngle(prev.x, prev.y, curr.x, curr.y, next.x, next.y);
                        if (ang > bestAngle) {
                            bestAngle = ang;
                            bestIdx = i;
                        }
                    }
                    if (bestIdx < verts.size()) {
                        verts.erase(verts.begin() + ptrdiff_t(bestIdx));
                        changed = true;
                        continue;
                    }

                    for (size_t i = 0; i < verts.size(); ++i) {
                        const size_t j = (i + 1) % verts.size();
                        const double dx = verts[j].x - verts[i].x;
                        const double dy = verts[j].y - verts[i].y;
                        if (std::sqrt(dx * dx + dy * dy) < minEdgeLen) {
                            verts[i].x = 0.5 * (verts[i].x + verts[j].x);
                            verts[i].y = 0.5 * (verts[i].y + verts[j].y);
                            verts.erase(verts.begin() + ptrdiff_t(j));
                            changed = true;
                            break;
                        }
                    }
                }

                auto computePolyRms = [&](const std::vector<Pt2>& poly) -> double {
                    double errSum = 0.0;
                    for (size_t i = 1; i < raw.size(); ++i) {
                        const double x0 = double(raw[i - 1].x), y0 = double(raw[i - 1].y);
                        const double x1 = double(raw[i].x), y1 = double(raw[i].y);
                        const double ds = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
                        if (ds <= 1e-6) continue;
                        const double mx = 0.5 * (x0 + x1);
                        const double my = 0.5 * (y0 + y1);
                        double bestD = 1e18;
                        for (size_t e = 0; e < poly.size(); ++e) {
                            const Pt2& a = poly[e];
                            const Pt2& b = poly[(e + 1) % poly.size()];
                            const double d = pointToSegmentDist(mx, my, a.x, a.y, b.x, b.y);
                            if (d < bestD) bestD = d;
                        }
                        errSum += bestD * bestD * ds;
                    }
                    return std::sqrt(std::max(0.0, errSum / weightSum)) / std::max(1e-4, 0.5 * maxDim);
                };

                if (verts.size() == 3) {
                    bool anglesOk = true;
                    constexpr double kMinTriAngle = 15.0 * (kPi / 180.0);
                    constexpr double kMaxTriAngle = 150.0 * (kPi / 180.0);
                    for (size_t i = 0; i < 3; ++i) {
                        const Pt2& prev = verts[(i + 2) % 3];
                        const Pt2& curr = verts[i];
                        const Pt2& next = verts[(i + 1) % 3];
                        const double ang = interiorAngle(prev.x, prev.y, curr.x, curr.y, next.x, next.y);
                        if (ang < kMinTriAngle || ang > kMaxTriAngle) {
                            anglesOk = false;
                            break;
                        }
                    }
                    if (anglesOk) {
                        polyRmsNorm = computePolyRms(verts);
                        if (polyRmsNorm < 0.12) {
                            polyRes.matched = true;
                            polyRes.kind = ShapeKind::Triangle;
                            polyRes.label = "Triangle";
                            polyRes.points.reserve(4);
                            for (size_t i = 0; i < 3; ++i) {
                                polyRes.points.push_back({float(verts[i].x), float(verts[i].y), avgPressure, 0});
                            }
                            polyRes.points.push_back(polyRes.points.front());
                        }
                    }
                } else if (verts.size() == 4) {
                    bool anglesOk = true;
                    constexpr double kMinRectAngle = 65.0 * (kPi / 180.0);
                    constexpr double kMaxRectAngle = 115.0 * (kPi / 180.0);
                    for (size_t i = 0; i < 4; ++i) {
                        const Pt2& prev = verts[(i + 3) % 4];
                        const Pt2& curr = verts[i];
                        const Pt2& next = verts[(i + 1) % 4];
                        const double ang = interiorAngle(prev.x, prev.y, curr.x, curr.y, next.x, next.y);
                        if (ang < kMinRectAngle || ang > kMaxRectAngle) {
                            anglesOk = false;
                            break;
                        }
                    }
                    if (anglesOk) {
                        // Average angles fourfold so perpendicular edges agree on orientation.
                        double sumCos4 = 0.0, sumSin4 = 0.0;
                        for (size_t i = 0; i < 4; ++i) {
                            const Pt2& a = verts[i];
                            const Pt2& b = verts[(i + 1) % 4];
                            const double dx = b.x - a.x;
                            const double dy = b.y - a.y;
                            const double len = std::sqrt(dx * dx + dy * dy);
                            if (len > 1e-6) {
                                const double ang = std::atan2(dy, dx);
                                sumCos4 += len * std::cos(4.0 * ang);
                                sumSin4 += len * std::sin(4.0 * ang);
                            }
                        }
                        double theta = 0.25 * std::atan2(sumSin4, sumCos4); // in [-pi/4, pi/4]
                        constexpr double kAxisSnap = 10.0 * (kPi / 180.0);
                        if (std::abs(theta) <= kAxisSnap) {
                            theta = 0.0;
                        }

                        const double ux = std::cos(theta);
                        const double uy = std::sin(theta);
                        const double nx = -uy;
                        const double ny = ux;

                        double uProj[4], nProj[4];
                        for (size_t i = 0; i < 4; ++i) {
                            uProj[i] = verts[i].x * ux + verts[i].y * uy;
                            nProj[i] = verts[i].x * nx + verts[i].y * ny;
                        }
                        std::sort(uProj, uProj + 4);
                        std::sort(nProj, nProj + 4);
                        const double u0 = 0.5 * (uProj[0] + uProj[1]);
                        const double u1 = 0.5 * (uProj[2] + uProj[3]);
                        const double n0 = 0.5 * (nProj[0] + nProj[1]);
                        const double n1 = 0.5 * (nProj[2] + nProj[3]);

                        if ((u1 - u0) >= 12.0 * invZ && (n1 - n0) >= 12.0 * invZ) {
                            std::vector<Pt2> rect = {
                                {u0 * ux + n0 * nx, u0 * uy + n0 * ny},
                                {u1 * ux + n0 * nx, u1 * uy + n0 * ny},
                                {u1 * ux + n1 * nx, u1 * uy + n1 * ny},
                                {u0 * ux + n1 * nx, u0 * uy + n1 * ny},
                            };
                            polyRmsNorm = computePolyRms(rect);
                            if (polyRmsNorm < 0.12) {
                                polyRes.matched = true;
                                polyRes.kind = ShapeKind::Rect;
                                polyRes.label = "Rectangle";
                                polyRes.points.reserve(5);
                                for (const auto& c : rect) {
                                    polyRes.points.push_back({float(c.x), float(c.y), avgPressure, 0});
                                }
                                polyRes.points.push_back(polyRes.points.front());
                            }
                        }
                    }
                }
            }
        }

        // A square can pass the circle cutoff (circleCv ~ 0.11), but its polygon error is near zero.
        if (polyRes.matched && (!isCircle || polyRmsNorm < circleCv)) {
            return polyRes;
        }

        if (isCircle) {
            constexpr int kSegments = 72;
            constexpr double kTwoPi = 6.28318530717958647692;
            SnapResult res;
            res.matched = true;
            res.kind = ShapeKind::Circle;
            res.label = "Circle";
            res.points.reserve(size_t(kSegments + 1));
            for (int i = 0; i < kSegments; ++i) {
                const double a = kTwoPi * double(i) / double(kSegments);
                const float px = float(cx + circleR * std::cos(a));
                const float py = float(cy + circleR * std::sin(a));
                res.points.push_back({px, py, avgPressure, 0});
            }
            if (!res.points.empty()) res.points.push_back(res.points.front());
            return res;
        }

        return none;
    }

private:
    static double pointToSegmentDist(double px, double py,
                                     double ax, double ay,
                                     double bx, double by) {
        const double abx = bx - ax;
        const double aby = by - ay;
        const double abLen2 = abx * abx + aby * aby;
        if (abLen2 <= 1e-12) {
            const double dx = px - ax;
            const double dy = py - ay;
            return std::sqrt(dx * dx + dy * dy);
        }
        double t = ((px - ax) * abx + (py - ay) * aby) / abLen2;
        if (t < 0.0) t = 0.0;
        else if (t > 1.0) t = 1.0;
        const double projX = ax + t * abx;
        const double projY = ay + t * aby;
        const double dx = px - projX;
        const double dy = py - projY;
        return std::sqrt(dx * dx + dy * dy);
    }

    static double interiorAngle(double ax, double ay,
                                double bx, double by,
                                double cx, double cy) {
        const double ux = ax - bx, uy = ay - by;
        const double vx = cx - bx, vy = cy - by;
        const double lu = std::sqrt(ux * ux + uy * uy);
        const double lv = std::sqrt(vx * vx + vy * vy);
        if (lu <= 1e-9 || lv <= 1e-9) return 3.14159265358979323846;
        double c = (ux * vx + uy * vy) / (lu * lv);
        if (c < -1.0) c = -1.0;
        else if (c > 1.0) c = 1.0;
        return std::acos(c);
    }

    template <typename Pt>
    static void rdpRecurse(const std::vector<Pt>& pts, size_t first, size_t last,
                           double eps, std::vector<uint8_t>& keep) {
        if (last <= first + 1) return;
        double maxDist = -1.0;
        size_t maxIdx = first;
        for (size_t i = first + 1; i < last; ++i) {
            const double d = pointToSegmentDist(pts[i].x, pts[i].y,
                                                pts[first].x, pts[first].y,
                                                pts[last].x, pts[last].y);
            if (d > maxDist) {
                maxDist = d;
                maxIdx = i;
            }
        }
        if (maxDist > eps && maxIdx != first && maxIdx != last) {
            keep[maxIdx] = 1;
            rdpRecurse(pts, first, maxIdx, eps, keep);
            rdpRecurse(pts, maxIdx, last, eps, keep);
        }
    }

    template <typename Pt>
    static void rdpSimplify(const std::vector<Pt>& pts, double eps, std::vector<Pt>& out) {
        out.clear();
        if (pts.size() < 2) {
            out = pts;
            return;
        }
        std::vector<uint8_t> keep(pts.size(), 0);
        keep.front() = 1;
        keep.back() = 1;
        rdpRecurse(pts, 0, pts.size() - 1, eps, keep);
        out.reserve(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) {
            if (keep[i]) out.push_back(pts[i]);
        }
    }
};

} // namespace inkcanvas
