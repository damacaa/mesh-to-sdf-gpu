#!/usr/bin/env python3
"""Analyze tfm_sdf_benchmark output and generate summary tables and figures."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.colors import TwoSlopeNorm
import numpy as np


# Academic colorblind-safe palette aligned with UOC visual identity.
C_EXACT = "#1B365D"
C_SHELL = "#0088B8"
C_GBUF = "#D95F02"
C_SEED = "#1B9E77"
C_FLOOD = "#0072B2"
C_FIN = "#E69F00"
C_CLEAR = "#7570B3"
C_SPLAT = "#1B9E77"
C_RESOLVE = "#66A61E"
C_GRAY = "#6C757D"
C_RED = "#C0392B"


def setup_style() -> None:
    plt.rcParams.update({
        "font.family": "sans-serif",
        "font.sans-serif": ["DejaVu Sans", "Arial", "Helvetica"],
        "font.size": 9.5,
        "axes.titlesize": 10.5,
        "axes.titleweight": "bold",
        "axes.labelsize": 9.5,
        "xtick.labelsize": 8.5,
        "ytick.labelsize": 8.5,
        "legend.fontsize": 8.2,
        "axes.spines.top": False,
        "axes.spines.right": False,
        "axes.grid": True,
        "grid.alpha": 0.28,
        "grid.linestyle": "--",
        "figure.dpi": 150,
        "savefig.dpi": 300,
        "savefig.bbox": "tight",
    })


def load_json(path: Path) -> Any:
    with path.open("r", encoding="utf-8") as fh:
        return json.load(fh)


def find_matrix_row(
    rows: list[dict[str, Any]],
    model: str,
    res: int,
    method: str,
    variant: str | None = None,
    fmt: str = "GL_R32F",
) -> dict[str, Any] | None:
    for r in rows:
        if r["model"] == model and r["resolution"] == res and r["method"] == method and r["format"] == fmt:
            if variant is None or r["variant"] == variant:
                return r
    return None


def fmt_num(val: float, decimals: int, lang: str) -> str:
    text = f"{val:.{decimals}f}"
    return text.replace(".", ",") if lang == "es" else text


def tr(lang: str, en: str, es: str) -> str:
    return es if lang == "es" else en


def plot_scaling_triangles(scaling: list[dict[str, Any]], out_dir: Path, lang: str = "en") -> None:
    if not scaling:
        return
    # Separate synthetic icospheres, cube, and real meshes.
    iso = [r for r in scaling if r["label"].startswith("icosphere_")]
    iso.sort(key=lambda r: r["triangles"])
    real_signed = [r for r in scaling if r["label"] in ("suzanne", "sponza_signed")]
    sponza_u = [r for r in scaling if r["label"] == "sponza_unsigned"]
    cube = [r for r in scaling if r["label"] == "cube_12"]

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.2, 4.3))

    # Panel A: Total GPU time vs triangle count (log-log)
    iso_t = [r["triangles"] for r in iso]
    exact_pts = [(r["triangles"], r["exact_total_ms"]) for r in iso if r["exact_total_ms"] is not None]
    if exact_pts:
        ax1.plot([p[0] for p in exact_pts], [p[1] for p in exact_pts],
                 "-o", color=C_EXACT, lw=2.0, ms=5.5,
                 label=tr(lang, "ExactBaseline (icospheres)", "ExactBaseline (icoesferas)"))
    ax1.plot(iso_t, [r["shell_total_ms"] for r in iso],
             "-s", color=C_SHELL, lw=2.0, ms=5.5,
             label=tr(lang, "JfaVoxelShell JFA+1 (icospheres)", "JfaVoxelShell JFA+1 (icoesferas)"))
    ax1.plot(iso_t, [r["gbuf_total_ms"] for r in iso],
             "-^", color=C_GBUF, lw=2.0, ms=5.5,
             label=tr(lang, "JfaGBufferSplat JFA+1 (icospheres)", "JfaGBufferSplat JFA+1 (icoesferas)"))

    # Reference O(N) slope anchored on icosphere_s4
    s4 = next((r for r in iso if r["triangles"] == 5120 and r["exact_total_ms"]), None)
    if s4:
        xs = np.array([300.0, 300000.0])
        ys = s4["exact_total_ms"] * (xs / 5120.0)
        ax1.plot(xs, ys, ":", color=C_GRAY, lw=1.2,
                 label=tr(lang, "Linear O(N) reference slope", "Pendiente lineal O(N) de referencia"))

    # Overlay cube (giant-triangle anomaly) and real meshes
    for r in cube:
        ax1.scatter([r["triangles"]], [r["shell_total_ms"]], marker="D", s=55, color=C_RED, zorder=5,
                    label=tr(lang, "Control cube (12 large tris)", "Cubo de control (12 tri. grandes)"))
        if r["exact_total_ms"] is not None:
            ax1.scatter([r["triangles"]], [r["exact_total_ms"]], marker="o", s=45, facecolors="none",
                        edgecolors=C_EXACT, lw=1.4, zorder=5)
    for r in real_signed:
        if r["exact_total_ms"] is not None:
            ax1.scatter([r["triangles"]], [r["exact_total_ms"]], marker="*", s=110, color=C_EXACT, zorder=6)
        ax1.scatter([r["triangles"]], [r["shell_total_ms"]], marker="*", s=110, color=C_SHELL, zorder=6)
        ax1.scatter([r["triangles"]], [r["gbuf_total_ms"]], marker="*", s=110, color=C_GBUF, zorder=6)
        lbl = "Suzanne" if r["label"] == "suzanne" else tr(lang, "Sponza (signed)", "Sponza (con signo)")
        if r["exact_total_ms"] is not None:
            ax1.annotate(lbl, (r["triangles"], r["exact_total_ms"]),
                         textcoords="offset points", xytext=(-38, 7), fontsize=7.5, color=C_EXACT)
    for r in sponza_u:
        if r["exact_total_ms"] is not None:
            ax1.scatter([r["triangles"]], [r["exact_total_ms"]], marker="P", s=70, color=C_EXACT, zorder=6)
            ax1.annotate(tr(lang, "Sponza (unsigned)", "Sponza (sin signo)"), (r["triangles"], r["exact_total_ms"]),
                         textcoords="offset points", xytext=(20, -28), ha="right", fontsize=7.2, color=C_EXACT)

    res = scaling[0]["resolution"]
    ax1.set_xscale("log")
    ax1.set_yscale("log")
    ax1.set_ylim(0.45, 30000)
    ax1.set_xlabel(tr(lang, "Triangle count (N)", "Número de triángulos (N)"))
    ax1.set_ylabel(tr(lang, "Median GPU generation time (ms)", "Mediana de generación en GPU (ms)"))
    ax1.set_title(tr(lang, f"(a) Total GPU time vs. triangle count ({res}³)", f"(a) Tiempo total en GPU frente a triángulos ({res}³)"))
    ax1.legend(loc="upper left", fontsize=7.6, frameon=True, framealpha=0.92)

    # Panel B: JfaVoxelShell stage breakdown vs triangle count
    all_signed = iso + real_signed
    all_signed.sort(key=lambda r: r["triangles"])
    xs_b = [r["triangles"] for r in all_signed]
    ax2.plot(xs_b, [r["shell_seed_ms"] for r in all_signed], "-o", color=C_SEED, lw=1.9, ms=5,
             label=tr(lang, "Seed voxelization + resolve", "Siembra + resolución"))
    ax2.plot(xs_b, [r["shell_flood_ms"] for r in all_signed], "-s", color=C_FLOOD, lw=2.1, ms=5,
             label=tr(lang, "3D JFA+1 flood passes", "Propagación JFA+1 3D"))
    ax2.plot(xs_b, [r["shell_finalize_ms"] for r in all_signed], "-^", color=C_FIN, lw=1.9, ms=5,
             label=tr(lang, "Axial sign + finalize", "Signo axial + finalización"))
    ax2.plot(xs_b, [r["gbuf_flood_ms"] for r in all_signed], "--x", color=C_GBUF, lw=1.3, ms=4.5,
             label=tr(lang, "GBufferSplat flood passes", "Propagación GBufferSplat"))
    ax2.set_xscale("log")
    ax2.set_yscale("log")
    ax2.set_ylim(0.18, 45)
    ax2.set_xlabel(tr(lang, "Triangle count (N)", "Número de triángulos (N)"))
    ax2.set_ylabel(tr(lang, "Stage median GPU time (ms)", "Mediana por etapa en GPU (ms)"))
    ax2.set_title(tr(lang, f"(b) Stage breakdown at fixed resolution ({res}³)", f"(b) Desglose por etapas a resolución fija ({res}³)"))
    ax2.legend(loc="upper center", ncol=2, fontsize=7.4, frameon=True, framealpha=0.92)

    fig.tight_layout()
    fig.savefig(out_dir / "fig_scaling_triangles.png")
    plt.close(fig)


def plot_resolution_stages(matrix: list[dict[str, Any]], out_dir: Path, lang: str = "en") -> None:
    panels = [
        ("suzanne_4m", tr(lang, "Suzanne (3,936 tris, signed)", "Suzanne (3 936 tri., con signo)")),
        ("sponza_unsigned", tr(lang, "Crytek Sponza (262,266 tris, unsigned)", "Crytek Sponza (262 266 tri., sin signo)")),
        ("sponza_signed", tr(lang, "Crytek Sponza (262,266 tris, signed)", "Crytek Sponza (262 266 tri., con signo)")),
    ]
    res_list = [32, 64, 128, 256]
    fig, axes = plt.subplots(1, 3, figsize=(13.2, 4.2), sharey=True)

    for ax, (model_id, title) in zip(axes, panels):
        x = np.arange(len(res_list))
        w = 0.26

        exact_vals = []
        exact_chunked = []
        shell_tot, gbuf_tot = [], []
        for res in res_list:
            re = find_matrix_row(matrix, model_id, res, "ExactBaseline")
            exact_vals.append(re["timing"]["total"]["median_ms"] if re else np.nan)
            exact_chunked.append(bool(re and re.get("exact_dispatch_mode") == "chunked_z_slab"))

            rs = find_matrix_row(matrix, model_id, res, "JfaVoxelShell", "JFA+1")
            shell_tot.append(rs["timing"]["total"]["median_ms"] if rs else 0.0)

            rg = find_matrix_row(matrix, model_id, res, "JfaGBufferSplat", "JFA+1")
            gbuf_tot.append(rg["timing"]["total"]["median_ms"] if rg else 0.0)

        bars_e = ax.bar(x - w, np.nan_to_num(exact_vals, nan=0.0), w, color=C_EXACT, label="ExactBaseline")
        for idx, (val, is_ch) in enumerate(zip(exact_vals, exact_chunked)):
            if np.isnan(val):
                ax.text(x[idx] - w, 0.22, tr(lang, "skip", "omit."), rotation=90, ha="center", va="bottom", fontsize=7, color=C_RED)
            else:
                if is_ch:
                    bars_e[idx].set_hatch("//")
                    bars_e[idx].set_edgecolor("white")
                lbl = f"{fmt_num(val/1000, 1, lang)}s" if val >= 1000 else fmt_num(val, 1, lang)
                ax.text(x[idx] - w, val * 1.12, lbl, ha="center", va="bottom", fontsize=6.6, color=C_EXACT, rotation=45)

        st = np.array(shell_tot)
        gt = np.array(gbuf_tot)
        ax.bar(x, st, w, color=C_SHELL, label="JfaVoxelShell (JFA+1)")
        ax.bar(x + w, gt, w, color=C_GBUF, label="JfaGBufferSplat (JFA+1)")
        for idx in range(len(res_list)):
            ax.text(x[idx], st[idx] * 1.12, fmt_num(st[idx], 1, lang), ha="center", va="bottom", fontsize=6.5, color=C_SHELL, rotation=45)
            ax.text(x[idx] + w, gt[idx] * 1.12, fmt_num(gt[idx], 1, lang), ha="center", va="bottom", fontsize=6.5, color=C_GBUF, rotation=45)

        ax.set_yscale("log")
        ax.set_ylim(0.08, 120000)
        ax.set_xticks(x)
        ax.set_xticklabels([f"{r}³" for r in res_list])
        ax.set_xlabel(tr(lang, "Volume resolution", "Resolución del volumen"))
        ax.set_title(title)

    axes[0].set_ylabel(tr(lang, "Median GPU generation time (ms)", "Mediana de generación en GPU (ms)"))
    axes[0].legend(loc="upper left", frameon=True, framealpha=0.9)
    fig.suptitle(
        tr(lang,
           "Static SDF generation time across resolutions (GL_R32F; hatched = chunked Z-slab)",
           "Tiempo de generación de SDF estáticos por resolución (GL_R32F; rayado = bloques Z)"),
        fontsize=10.5, y=1.02,
    )
    fig.tight_layout()
    fig.savefig(out_dir / "fig_resolution_scaling.png")
    plt.close(fig)


def plot_error_and_variants(matrix: list[dict[str, Any]], out_dir: Path, lang: str = "en") -> None:
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.8, 4.4))

    models = [
        ("control_sphere", tr(lang, "Sphere", "Esfera")),
        ("suzanne_4m", "Suzanne"),
        ("sponza_unsigned", tr(lang, "Sponza (U)", "Sponza (sin)")),
        ("sponza_signed", tr(lang, "Sponza (S)", "Sponza (con)")),
    ]
    res_list = [32, 64, 128, 256]
    markers = {"control_sphere": "o", "suzanne_4m": "s", "sponza_unsigned": "^", "sponza_signed": "D"}
    for mid, mlabel in models:
        xs_s, ys_s = [], []
        xs_g, ys_g = [], []
        for res in res_list:
            rs = find_matrix_row(matrix, mid, res, "JfaVoxelShell", "JFA+1")
            if rs and rs["error_vs_ref"] is not None:
                xs_s.append(res)
                ys_s.append(rs["error_vs_ref"]["mae_voxels"])
            rg = find_matrix_row(matrix, mid, res, "JfaGBufferSplat", "JFA+1")
            if rg and rg["error_vs_ref"] is not None:
                xs_g.append(res)
                ys_g.append(rg["error_vs_ref"]["mae_voxels"])
        if xs_s:
            ax1.plot(xs_s, ys_s, "-", marker=markers[mid], color=C_SHELL, lw=1.7, ms=5.5,
                     label=f"Shell: {mlabel}")
        if xs_g:
            ax1.plot(xs_g, ys_g, "--", marker=markers[mid], color=C_GBUF, lw=1.5, ms=5.0,
                     alpha=0.9, label=f"GBuffer: {mlabel}")

    ax1.axhline(1.0, color=C_RED, linestyle=":", lw=1.6,
                label=tr(lang, "H2 limit (1.0 voxel)", "Cota H2 (1,0 vóxel)"))
    ax1.set_yscale("log")
    ax1.set_ylim(8e-5, 5.0)
    ax1.set_xticks(res_list)
    ax1.set_xticklabels([f"{r}³" for r in res_list])
    ax1.set_xlabel(tr(lang, "Volume resolution", "Resolución del volumen"))
    ax1.set_ylabel(tr(lang, "MAE (voxel widths, Δx)", "MAE (unidades de vóxel, Δx)"))
    ax1.set_title(tr(lang, "(a) Normalized MAE vs. resolution (JFA+1, GL_R32F)", "(a) MAE normalizado por resolución (JFA+1, GL_R32F)"))
    ax1.legend(ncol=3, fontsize=6.8, loc="lower left", frameon=True, framealpha=0.92)

    # Panel B: JFA variant comparison on Suzanne 128^3 and Sponza unsigned 128^3
    variants = ["Standard", "JFA+1", "1+JFA"]
    groups = [
        ("suzanne_4m", 128, "JfaVoxelShell", "Suzanne\nShell"),
        ("suzanne_4m", 128, "JfaGBufferSplat", "Suzanne\nGBuffer"),
        ("sponza_unsigned", 128, "JfaVoxelShell", tr(lang, "Sponza (U)\nShell", "Sponza (sin)\nShell")),
        ("control_sphere", 128, "JfaVoxelShell", tr(lang, "Sphere\nShell", "Esfera\nShell")),
    ]
    xg = np.arange(len(groups))
    bw = 0.25
    vcols = [C_EXACT, C_SHELL, C_SEED]
    for vi, var in enumerate(variants):
        vals = []
        for mid, res, meth, _ in groups:
            r = find_matrix_row(matrix, mid, res, meth, var)
            vals.append(r["error_vs_ref"]["rmse_voxels"] if (r and r["error_vs_ref"]) else np.nan)
        ax2.bar(xg + (vi - 1) * bw, vals, bw, color=vcols[vi], label=var)
    ax2.set_yscale("log")
    ax2.axhline(1.0, color=C_RED, linestyle=":", lw=1.4, label=tr(lang, "1.0 voxel", "1,0 vóxel"))
    ax2.set_xticks(xg)
    ax2.set_xticklabels([g[3] for g in groups])
    ax2.set_ylabel(tr(lang, "RMSE (voxel widths, Δx)", "RMSE (unidades de vóxel, Δx)"))
    ax2.set_title(tr(lang, "(b) JFA variant comparison at 128³ (GL_R32F)", "(b) Comparación de variantes JFA a 128³ (GL_R32F)"))
    ax2.legend(loc="upper right", frameon=True, framealpha=0.9)

    fig.tight_layout()
    fig.savefig(out_dir / "fig_error_precision_variants.png")
    plt.close(fig)


def plot_vram_breakdown(matrix: list[dict[str, Any]], out_dir: Path, lang: str = "en") -> None:
    res_list = [32, 64, 128, 256]
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.2, 4.2))

    # Panel A: Total allocated vs active temp VRAM for Sponza signed across resolutions
    x = np.arange(len(res_list))
    w = 0.26
    exact_tot, shell_alloc, shell_act = [], [], []
    for res in res_list:
        v_e = find_matrix_row(matrix, "sponza_unsigned", res, "ExactBaseline")
        ssbo = 262266 * 96 / (1024 * 1024)
        out32 = (res ** 3) * 4 / (1024 * 1024)
        exact_tot.append(out32 + ssbo if v_e is None else v_e["vram"]["total_allocated_mib"])
        rs = find_matrix_row(matrix, "sponza_unsigned", res, "JfaVoxelShell", "JFA+1")
        shell_alloc.append(rs["vram"]["total_allocated_mib"] if rs else 0.0)
        shell_act.append(rs["vram"]["total_active_mib"] if rs else 0.0)

    ax1.bar(x - w, exact_tot, w, color=C_EXACT, label=tr(lang, "ExactBaseline (SSBO + output)", "ExactBaseline (SSBO + salida)"))
    ax1.bar(x, shell_act, w, color=C_SHELL, label=tr(lang, "JfaVoxelShell (active buffers)", "JfaVoxelShell (buffers activos)"))
    ax1.bar(x + w, shell_alloc, w, color=C_GBUF, alpha=0.85, label=tr(lang, "JfaVoxelShell (all allocated)", "JfaVoxelShell (total reservado)"))
    for i in range(len(res_list)):
        ax1.text(x[i] - w, exact_tot[i] * 1.12, fmt_num(exact_tot[i], 1, lang), ha="center", va="bottom", fontsize=7, rotation=45)
        ax1.text(x[i], shell_act[i] * 1.12, fmt_num(shell_act[i], 1, lang), ha="center", va="bottom", fontsize=7, rotation=45)
        ax1.text(x[i] + w, shell_alloc[i] * 1.12, fmt_num(shell_alloc[i], 1, lang), ha="center", va="bottom", fontsize=7, rotation=45)
    ax1.set_yscale("log")
    ax1.set_ylim(1, 6000)
    ax1.set_xticks(x)
    ax1.set_xticklabels([f"{r}³" for r in res_list])
    ax1.set_xlabel(tr(lang, "Volume resolution", "Resolución del volumen"))
    ax1.set_ylabel(tr(lang, "Video memory (MiB)", "Memoria de vídeo (MiB)"))
    ax1.set_title(tr(lang, "(a) Peak VRAM on Sponza (GL_R32F output)", "(a) VRAM pico en Sponza (salida GL_R32F)"))
    ax1.legend(loc="upper left", frameon=True, framealpha=0.9)

    # Panel B: Component stack at 256^3 for Sponza
    cats = [
        "Exact\nR32F",
        "Exact\nR16F",
        tr(lang, "Shell (U)\nR32F", "Shell (sin)\nR32F"),
        tr(lang, "Shell (S)\nR16F", "Shell (con)\nR16F"),
        "GBuffer\nR16F",
        tr(lang, "Camera\nAccum.", "Acum.\ncámara"),
    ]
    res = 256
    vx = res ** 3 / (1024 * 1024)
    ssbo = 262266 * 96 / (1024 * 1024)
    out = np.array([vx * 4, vx * 2, vx * 4, vx * 2, vx * 2, vx * 2])
    ssbo_a = np.array([ssbo, ssbo, ssbo, ssbo, 0.0, 0.0])
    atomic = np.array([0, 0, vx * 4, vx * 4, vx * 4, vx * 4])
    wind = np.array([0, 0, 0, vx * 4, 0, 0])
    ping = np.array([0, 0, vx * 64, vx * 64, vx * 64, vx * 64])
    pers = np.array([0, 0, 0, 0, 0, vx * 32])
    atlas = np.array([0, 0, 0, 0, 18.0, 0.0])

    xc = np.arange(len(cats))
    b = np.zeros_like(out)
    for arr, col, lbl in [
        (out, C_EXACT, tr(lang, "Output 3D texture", "Textura 3D de salida")),
        (ssbo_a, C_GRAY, tr(lang, "Triangle SSBO (24 MiB)", "SSBO de triángulos (24 MiB)")),
        (atomic, C_SEED, tr(lang, "Atomic seed grid (4 B/vx)", "Semillas atómicas (4 B/vx)")),
        (wind, C_FIN, tr(lang, "Winding delta grid (4 B/vx)", "Cruces orientados (4 B/vx)")),
        (ping, C_FLOOD, tr(lang, "JFA ping-pong pos+norm (64 B/vx)", "JFA ping-pong pos+norm (64 B/vx)")),
        (pers, C_CLEAR, tr(lang, "Persistent seeds (32 B/vx)", "Semillas persistentes (32 B/vx)")),
        (atlas, C_GBUF, tr(lang, "6-view ortho atlas (18 MiB)", "Atlas ortográfico 6 vistas (18 MiB)")),
    ]:
        ax2.bar(xc, arr, 0.62, bottom=b, color=col, label=lbl)
        b += arr
    for i, tot in enumerate(b):
        ax2.text(xc[i], tot + 25, f"{tot:.0f}", ha="center", va="bottom", fontsize=7.5)
    ax2.set_xticks(xc)
    ax2.set_xticklabels(cats, fontsize=8)
    ax2.set_ylabel(tr(lang, "Active VRAM (MiB)", "VRAM activa (MiB)"))
    ax2.set_ylim(0, max(b) * 1.32)
    ax2.set_title(tr(lang, "(b) Active VRAM breakdown at 256³ (Sponza)", "(b) Desglose de VRAM activa a 256³ (Sponza)"))
    ax2.legend(loc="upper left", ncol=2, fontsize=6.9, frameon=True, framealpha=0.92)

    fig.tight_layout()
    fig.savefig(out_dir / "fig_vram_breakdown.png")
    plt.close(fig)


def plot_camera_accumulation(camera: list[dict[str, Any]], out_dir: Path, lang: str = "en") -> None:
    if not camera:
        return
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.2, 4.2))
    styles = [
        (64, "normal_signed", "--o", C_SHELL, tr(lang, "64³ normal-signed", "64³ signo normal")),
        (128, "normal_signed", "-o", C_EXACT, tr(lang, "128³ normal-signed", "128³ signo normal")),
        (64, "thin_slab_0_9vx", "--s", C_FIN, tr(lang, "64³ thin slab (0.9 vx)", "64³ lámina fina (0,9 vx)")),
        (128, "thin_slab_0_9vx", "-s", C_GBUF, tr(lang, "128³ thin slab (0.9 vx)", "128³ lámina fina (0,9 vx)")),
    ]
    for res, mode, st, col, lbl in styles:
        sub = [r for r in camera if r["resolution"] == res and r["sign_mode"] == mode]
        if not sub:
            continue
        sub.sort(key=lambda r: r["view_count"])
        vs = [r["view_count"] for r in sub]
        ax1.plot(vs, [r["mae_m"] * 1000.0 for r in sub], st, color=col, lw=1.8, ms=4.8, label=lbl)
        ax2.plot(vs, [r["sign_match_pct"] for r in sub], st, color=col, lw=1.8, ms=4.8, label=lbl)

    ax1.set_yscale("log")
    ax1.set_xticks(range(1, 13))
    ax1.set_xlabel(tr(lang, "Accumulated camera views", "Vistas de cámara acumuladas"))
    ax1.set_ylabel(tr(lang, "Global MAE (mm)", "MAE global (mm)"))
    ax1.set_title(tr(lang, "(a) Distance error vs. accumulated views (Suzanne, W = 2 m)", "(a) Error de distancia según vistas (Suzanne, W = 2 m)"))
    ax1.legend(loc="upper right", frameon=True, framealpha=0.9)

    ax2.set_xticks(range(1, 13))
    ax2.set_xlabel(tr(lang, "Accumulated camera views", "Vistas de cámara acumuladas"))
    ax2.set_ylabel(tr(lang, "Sign agreement (%)", "Coincidencia de signo (%)"))
    ax2.set_ylim(85, 100.5)
    ax2.set_title(tr(lang, "(b) Sign agreement vs. accumulated views", "(b) Coincidencia de signo según vistas"))
    ax2.legend(loc="lower right", frameon=True, framealpha=0.9)

    fig.tight_layout()
    fig.savefig(out_dir / "fig_camera_accumulation.png")
    plt.close(fig)


def plot_dynamic_sponza(dynamic: list[dict[str, Any]], out_dir: Path, lang: str = "en") -> None:
    if not dynamic:
        return
    fig, axes = plt.subplots(1, 2, figsize=(11.2, 4.2), sharey=True)
    for ax, mode, title in [
        (axes[0], "MovingMesh", tr(lang, "(a) MovingMesh (Suzanne, seed reuse)", "(a) MovingMesh (Suzanne, reutilización)")),
        (axes[1], "StretchingBox", tr(lang, "(b) StretchingBox (per-frame rebuild)", "(b) StretchingBox (reconstrucción continua)")),
    ]:
        sub = [r for r in dynamic if r["mode"] == mode]
        sub.sort(key=lambda r: r["dynamic_resolution"])
        if not sub:
            continue
        x = np.arange(len(sub))
        clr = np.array([r["clear_median_ms"] for r in sub])
        spl = np.array([r["splat_median_ms"] for r in sub])
        rsv = np.array([r["resolve_median_ms"] for r in sub])
        fld = np.array([r["flood_median_ms"] for r in sub])
        fin = np.array([r["finalize_median_ms"] for r in sub])

        b = np.zeros_like(clr)
        for arr, col, lbl in [
            (clr, C_CLEAR, tr(lang, "Clear", "Borrado")),
            (spl, C_SPLAT, tr(lang, "G-Buffer splat", "Proyección G-Buffer")),
            (rsv, C_RESOLVE, tr(lang, "Seed resolve", "Resolución semillas")),
            (fld, C_FLOOD, tr(lang, "3D JFA flood", "Propagación JFA 3D")),
            (fin, C_FIN, tr(lang, "Finalize", "Finalización")),
        ]:
            ax.bar(x, arr, 0.62, bottom=b, color=col, label=lbl)
            b += arr
        for i, r in enumerate(sub):
            tot = r["dynamic_build_median_ms"]
            ax.text(x[i], max(b[i], tot) + 0.08, fmt_num(tot, 2, lang), ha="center", va="bottom", fontsize=7.5)
        ax.set_xticks(x)
        ax.set_xticklabels([f"{r['dynamic_resolution']}³\n({r['voxel_size_mm']:.0f} mm)" for r in sub], fontsize=7.8)
        ax.set_xlabel(tr(lang, "Dynamic volume resolution (voxel width)", "Resolución del volumen dinámico (tamaño de vóxel)"))
        ax.set_title(title)

    axes[0].set_ylabel(tr(lang, "Per-frame dynamic SDF GPU time (ms)", "Tiempo en GPU del SDF dinámico / fotograma (ms)"))
    axes[0].legend(loc="upper left", frameon=True, framealpha=0.9)
    fig.tight_layout()
    fig.savefig(out_dir / "fig_dynamic_sponza_stages.png")
    plt.close(fig)


def lighting_step_scale(rows: list[dict[str, Any]]) -> float | None:
    """Keep earlier runs without a recorded scale separate from paired runs."""
    scales = {r.get("sdf_step_scale") for r in rows}
    if len(scales) > 1:
        raise ValueError("The lighting rows must use the same SDF step scale.")
    return next(iter(scales), None)


def plot_viewer_and_lighting(viewer: list[dict[str, Any]], lighting: list[dict[str, Any]], out_dir: Path, lang: str = "en") -> None:
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.8, 4.3))

    if viewer:
        defaults = [r for r in viewer if r["label"] == "default"]
        defaults.sort(key=lambda r: r["scene_index"])
        short_names = {
            1: "S1\nCornell",
            2: tr(lang, "S2\nPrimitives", "S2\nPrimitivas"),
            3: tr(lang, "S3\nHybrid", "S3\nHíbrida"),
            4: tr(lang, "S4\nTex. Only", "S4\nSolo tex."),
            5: tr(lang, "S5\nTex. Room", "S5\nEstancia"),
            6: "S6\nSponza",
        }
        labels = [short_names.get(r["scene_index"], f"S{r['scene_index']}") for r in defaults]
        x = np.arange(len(defaults))
        trace = np.array([r["path_trace_median_ms"] for r in defaults])
        other = np.maximum(0.0, np.array([r["render_median_ms"] for r in defaults]) - trace)
        dyn = np.array([r["dynamic_build_median_ms"] for r in defaults])

        ax1.bar(x, trace, 0.58, color=C_FLOOD, label="Path tracing (1 SPP)")
        ax1.bar(x, other, 0.58, bottom=trace, color=C_SEED, label="SVGF + G-Buffer + FXAA")
        ax1.bar(x, dyn, 0.58, bottom=trace + other, color=C_GBUF, label=tr(lang, "Dynamic SDF update", "Actualización SDF dinámico"))
        ax1.axhline(16.67, color=C_RED, linestyle=":", lw=1.4,
                    label=tr(lang, "60 FPS budget (16.67 ms)", "Presupuesto 60 FPS (16,67 ms)"))
        for i, tot in enumerate(trace + other + dyn):
            ax1.text(x[i], tot + 0.25, f"{fmt_num(tot, 2, lang)} ms\n({1000/tot:.0f} FPS eq.)", ha="center", va="bottom", fontsize=6.7)
        ax1.set_xticks(x)
        ax1.set_xticklabels(labels, fontsize=8)
        ax1.set_ylabel(tr(lang, "Sum of median GPU times (ms)", "Suma de medianas en GPU (ms)"))
        ax1.set_ylim(0, max(18.5, float(np.max(trace + other + dyn)) * 1.25))
        ax1.set_title(tr(lang, "(a) Interactive viewer frame time (960×540)", "(a) Tiempo de fotograma del visor (960×540)"))
        ax1.legend(loc="upper left", fontsize=7.4, frameon=True, framealpha=0.9)

    if lighting:
        scenes = [
            ("cornell_box", "Cornell Box"),
            ("hybrid_suzanne", "Hybrid Mesh+SDF"),
            ("texture_only_suzanne", "3D Texture Only"),
        ]
        res_list = sorted({r["resolution"] for r in lighting if r["scene"] == "cornell_box"})
        markers = {"cornell_box": "o", "hybrid_suzanne": "s", "texture_only_suzanne": "^"}
        for stag, slbl in scenes:
            xs, ys_s, ys_g = [], [], []
            for res in res_list:
                rs = next((r for r in lighting if r["scene"] == stag and r["resolution"] == res
                           and r["method"] == "JfaVoxelShell" and r["variant"] == "JFA+1" and r["format"] == "GL_R32F"), None)
                rg = next((r for r in lighting if r["scene"] == stag and r["resolution"] == res
                           and r["method"] == "JfaGBufferSplat" and r["variant"] == "JFA+1" and r["format"] == "GL_R32F"), None)
                if rs and rg:
                    xs.append(res)
                    ys_s.append(rs["rmse_vs_same_res_exact"])
                    ys_g.append(rg["rmse_vs_same_res_exact"])
            if xs:
                ax2.plot(xs, ys_s, "-", marker=markers[stag], color=C_SHELL, lw=1.8, ms=5.5, label=f"Shell: {slbl}")
                ax2.plot(xs, ys_g, "--", marker=markers[stag], color=C_GBUF, lw=1.5, ms=5.0, label=f"GBuffer: {slbl}")
        ax2.set_yscale("log")
        ax2.margins(y=0.15)
        ax2.set_xticks(res_list)
        ax2.set_xticklabels([f"{r}³" for r in res_list])
        ax2.set_xlabel(tr(lang, "Volume resolution", "Resolución del volumen"))
        ax2.set_ylabel(tr(lang, "Linear RGB RMSE vs. ExactBaseline", "RMSE RGB lineal frente a ExactBaseline"))
        samples = lighting[0]["raw_frames"]
        scale = lighting_step_scale(lighting)
        step = tr(lang, f", step ×{scale:.2f}", f", paso ×{fmt_num(scale, 2, lang)}") if scale is not None else ""
        ax2.set_title(tr(lang, f"(b) Lighting error (paired {samples} SPP{step})", f"(b) Error de iluminación ({samples} SPP{step})"))
        ax2.legend(ncol=2, fontsize=7.2, loc="upper center", bbox_to_anchor=(0.5, -0.18), frameon=False)

    fig.tight_layout()
    fig.savefig(out_dir / "fig_viewer_and_lighting.png")
    plt.close(fig)


def plot_slices(slice_dir: Path, out_dir: Path, lang: str = "en") -> None:
    meta_path = slice_dir / "slices_meta.json"
    if not meta_path.exists():
        return
    meta = load_json(meta_path)

    def load_slice(model: str, res: int, method: str) -> tuple[np.ndarray, dict[str, Any]] | None:
        m = next((x for x in meta if x["model"] == model and x["resolution"] == res and x["method"] == method), None)
        if not m:
            return None
        p = slice_dir / m["file"]
        if not p.exists():
            return None
        arr = np.fromfile(p, dtype=np.float32).reshape(res, res)
        return arr, m

    # Figure: Sponza unsigned 128^3 (or 64^3 fallback) and Suzanne 128^3 slice error with colorbars
    pairs = []
    if load_slice("suzanne_4m", 128, "ExactBaseline"):
        pairs.append(("suzanne_4m", 128, tr(lang, "Suzanne (128³, W = 4 m, signed)", "Suzanne (128³, W = 4 m, con signo)")))
    if load_slice("sponza_unsigned", 128, "ExactBaseline"):
        pairs.append(("sponza_unsigned", 128, tr(lang, "Crytek Sponza (128³, W = 30 m, unsigned)", "Crytek Sponza (128³, W = 30 m, sin signo)")))
    elif load_slice("sponza_unsigned", 64, "ExactBaseline"):
        pairs.append(("sponza_unsigned", 64, tr(lang, "Crytek Sponza (64³, W = 30 m, unsigned)", "Crytek Sponza (64³, W = 30 m, sin signo)")))
    if load_slice("sponza_signed", 128, "ExactBaseline"):
        pairs.append(("sponza_signed", 128, tr(lang, "Crytek Sponza (128³, W = 30 m, signed)", "Crytek Sponza (128³, W = 30 m, con signo)")))
    elif load_slice("sponza_signed", 64, "ExactBaseline"):
        pairs.append(("sponza_signed", 64, tr(lang, "Crytek Sponza (64³, W = 30 m, signed)", "Crytek Sponza (64³, W = 30 m, con signo)")))

    if pairs:
        fig, axes = plt.subplots(len(pairs), 3, figsize=(11.6, 3.45 * len(pairs)))
        if len(pairs) == 1:
            axes = np.expand_dims(axes, axis=0)
        for row_idx, (mid, res, label) in enumerate(pairs):
            ref, m = load_slice(mid, res, "ExactBaseline")
            sh = load_slice(mid, res, "JfaVoxelShell")
            gb = load_slice(mid, res, "JfaGBufferSplat")
            vx = m["world_size_m"] / res
            vmax_err = 1.0  # in voxels

            ax0, ax1, ax2 = axes[row_idx]
            if m["unsigned"]:
                im0 = ax0.imshow(ref / vx, origin="lower", cmap="viridis", vmin=0, vmax=max(5.0, np.percentile(ref / vx, 98)))
                ax0.contour(ref / vx, levels=np.arange(0, max(6.0, np.max(ref / vx)), 3.0), colors="white", linewidths=0.45, alpha=0.55)
            else:
                lim = max(abs(float(np.min(ref / vx))), abs(float(np.max(ref / vx)))) * 0.65
                im0 = ax0.imshow(ref / vx, origin="lower", cmap="RdBu_r", norm=TwoSlopeNorm(vmin=-lim, vcenter=0.0, vmax=lim))
                ax0.contour(ref, levels=[0.0], colors="black", linewidths=0.9)
            ax0.set_title(f"{label}\nExactBaseline (Δx)")
            ax0.axis("off")
            cb0 = fig.colorbar(im0, ax=ax0, fraction=0.046, pad=0.03)
            cb0.set_label(tr(lang, "Distance (Δx)", "Distancia (Δx)"), fontsize=7.5)

            for ax, tup, mname in [(ax1, sh, "JfaVoxelShell (JFA+1)"), (ax2, gb, "JfaGBufferSplat (JFA+1)")]:
                if tup is None:
                    ax.axis("off")
                    continue
                cand, _ = tup
                err_vx = np.abs(cand - ref) / vx
                vmax_cur = max(0.25, min(4.0, float(np.percentile(err_vx, 99.5))))
                if mid == "suzanne_4m":
                    vmax_cur = 0.5
                else:
                    vmax_cur = 2.0
                im = ax.imshow(err_vx, origin="lower", cmap="inferno", vmin=0.0, vmax=vmax_cur)
                if not m["unsigned"]:
                    ax.contour(ref, levels=[0.0], colors="cyan", linewidths=0.65)
                mae_s = fmt_num(float(np.mean(err_vx)), 4, lang)
                ax.set_title(tr(lang, f"|{mname} − Ref|\nSlice MAE = {mae_s} Δx", f"|{mname} − Ref|\nMAE de corte = {mae_s} Δx"))
                ax.axis("off")
                cb = fig.colorbar(im, ax=ax, fraction=0.046, pad=0.03)
                cb.set_label(tr(lang, "Abs. error (Δx)", "Error abs. (Δx)"), fontsize=7.5)

        fig.tight_layout()
        fig.savefig(out_dir / "fig_slices_error_matrix.png")
        plt.close(fig)

    # Camera accumulation slices for Suzanne 128^3
    ref_cam = slice_dir / "suzanne_cam_128_ref.bin"
    if ref_cam.exists():
        res = 128
        vx = 2.0 / res
        ref = np.fromfile(ref_cam, dtype=np.float32).reshape(res, res)
        view_ids = [1, 2, 6, 12]
        fig, axes = plt.subplots(1, 4, figsize=(12.8, 3.2))
        fig.subplots_adjust(wspace=0.14, right=0.91)
        for ax, vid in zip(axes, view_ids):
            p = slice_dir / f"suzanne_cam_128_v{vid}.bin"
            if not p.exists():
                ax.axis("off")
                continue
            cand = np.fromfile(p, dtype=np.float32).reshape(res, res)
            err_vx = np.abs(cand - ref) / vx
            im = ax.imshow(err_vx, origin="lower", cmap="inferno", vmin=0.0, vmax=3.0)
            ax.contour(ref, levels=[0.0], colors="cyan", linewidths=0.7)
            mismatch = (cand < 0.0) != (ref < 0.0)
            sign_pct = 100.0 * (1.0 - np.mean(mismatch))
            lbl = tr(lang, "1 view" if vid == 1 else f"{vid} views", "1 vista" if vid == 1 else f"{vid} vistas")
            mae_s = fmt_num(float(np.mean(err_vx)), 3, lang)
            sign_s = fmt_num(float(sign_pct), 1, lang)
            ax.set_title(tr(lang, f"{lbl}\nMAE={mae_s} Δx | sign={sign_s}%", f"{lbl}\nMAE={mae_s} Δx | signo={sign_s}%"), fontsize=8.3)
            ax.axis("off")
        cax = fig.add_axes([0.925, 0.14, 0.014, 0.69])
        cbar = fig.colorbar(im, cax=cax)
        cbar.set_label(tr(lang, "Absolute error (Δx)", "Error absoluto (Δx)"), fontsize=8.5)
        fig.suptitle(
            tr(lang,
               "Multi-view camera G-Buffer seed accumulation (Suzanne 128³, mid XZ plane)",
               "Acumulación multivista de semillas del G-Buffer de cámara (Suzanne 128³, plano XZ central)"),
            fontsize=10.5, y=1.06,
        )
        fig.savefig(out_dir / "fig_slices_camera_accum.png")
        plt.close(fig)


def plot_lighting_grid(img_dir: Path, out_dir: Path, lang: str = "en") -> None:
    specs = [
        ("cornell_box", "Cornell Box (128³)", "light_cornell_box_exact_128.png",
         "light_cornell_box_JfaVoxelShell_128.png", "light_cornell_box_JfaVoxelShell_128_diff5x.png",
         "light_cornell_box_JfaGBufferSplat_128_diff5x.png"),
        ("hybrid_suzanne", "Hybrid Mesh+SDF (128³)", "light_hybrid_suzanne_exact_128.png",
         "light_hybrid_suzanne_JfaVoxelShell_128.png", "light_hybrid_suzanne_JfaVoxelShell_128_diff5x.png",
         "light_hybrid_suzanne_JfaGBufferSplat_128_diff5x.png"),
        ("texture_only_suzanne", "3D Texture Only (128³)", "light_texture_only_suzanne_exact_128.png",
         "light_texture_only_suzanne_JfaVoxelShell_128.png", "light_texture_only_suzanne_JfaVoxelShell_128_diff5x.png",
         "light_texture_only_suzanne_JfaGBufferSplat_128_diff5x.png"),
    ]
    avail = [s for s in specs if all((img_dir / fn).exists() for fn in s[2:])]
    if not avail:
        return
    fig, axes = plt.subplots(len(avail), 4, figsize=(13.0, 2.55 * len(avail)))
    if len(avail) == 1:
        axes = np.expand_dims(axes, axis=0)
    col_titles = ["ExactBaseline (ref.)", "JfaVoxelShell (JFA+1)", "5× |Shell − Exact|", "5× |GBuffer − Exact|"]
    for r, (_, rtitle, f0, f1, f2, f3) in enumerate(avail):
        for c, fn in enumerate([f0, f1, f2, f3]):
            img = plt.imread(img_dir / fn)
            axes[r, c].imshow(img)
            axes[r, c].set_xticks([])
            axes[r, c].set_yticks([])
            if r == 0:
                axes[r, c].set_title(col_titles[c], fontsize=9.5)
            if c == 0:
                axes[r, c].set_ylabel(rtitle, fontsize=8.8, fontweight="bold")
    fig.tight_layout(pad=0.6)
    fig.savefig(out_dir / "fig_lighting_visual_grid.png")
    plt.close(fig)

    # Sponza resolution comparison strip (64^3, 128^3, 256^3, and 5x |128 - 256|)
    sp_specs = [
        ("Sponza PBR + SDF", "light_sponza_pbr_shell_64.png", "light_sponza_pbr_shell_128.png",
         "light_sponza_pbr_shell_256.png", "light_sponza_pbr_shell_128_diff5x.png"),
        (tr(lang, "Sponza SDF only", "Sponza solo SDF"), "light_sponza_sdf_shell_64.png", "light_sponza_sdf_shell_128.png",
         "light_sponza_sdf_shell_256.png", "light_sponza_sdf_shell_128_diff5x.png"),
    ]
    if all(all((img_dir / fn).exists() for fn in s[1:]) for s in sp_specs):
        fig, axes = plt.subplots(2, 4, figsize=(13.0, 4.9))
        ctitles = ["64³ (Δx = 469 mm)", "128³ (Δx = 234 mm)", "256³ (Δx = 117 mm)", "5× |128³ − 256³|"]
        for r, (rtitle, f0, f1, f2, f3) in enumerate(sp_specs):
            for c, fn in enumerate([f0, f1, f2, f3]):
                axes[r, c].imshow(plt.imread(img_dir / fn))
                axes[r, c].set_xticks([])
                axes[r, c].set_yticks([])
                if r == 0:
                    axes[r, c].set_title(ctitles[c], fontsize=9.5)
                if c == 0:
                    axes[r, c].set_ylabel(rtitle, fontsize=9.0, fontweight="bold")
        fig.tight_layout(pad=0.6)
        fig.savefig(out_dir / "fig_sponza_lighting_grid.png")
        plt.close(fig)


def sign_agreement(row: dict[str, Any], metrics: dict[str, Any], precision: int = 4) -> str:
    if row["unsigned_distance"]:
        return "—"
    return f"{metrics['sign_match_pct']:.{precision}f}"


def write_markdown_report(base_dir: Path, out_path: Path) -> None:
    manifest = load_json(base_dir / "manifest.json")
    lines: list[str] = []
    lines.append("# PEC 4 SDF Benchmark Summary\n")
    lines.append(f"- **GPU**: {manifest.get('gpu_renderer', '')}")
    lines.append(f"- **OpenGL**: {manifest.get('gl_version', '')}")
    lines.append(f"- **Dedicated VRAM**: {manifest.get('dedicated_vram_mib', 0):.0f} MiB")
    lines.append(f"- **Build type**: {manifest.get('build_type', 'unknown')}")
    lines.append(f"- **Chunked ref max diff**: {manifest.get('chunked_reference_verification_max_diff_m', 0)} m")
    lines.append(f"- **Started / Finished (UTC)**: {manifest.get('started_utc')} / {manifest.get('finished_utc')}\n")

    analytic_p = base_dir / "analytic.json"
    if analytic_p.exists():
        lines.append("## 1. Analytic Control Validation (OE3)\n")
        lines.append("| Model | Tris | Res | Format | Max sagitta (mm) | MAE (mm) | RMSE (mm) | Max err (mm) | Sign match (%) |")
        lines.append("| :--- | ---: | ---: | :--- | ---: | ---: | ---: | ---: | ---: |")
        for r in load_json(analytic_p):
            lines.append(
                f"| {r['model']} | {r['triangles']} | {r['resolution']}³ | {r['format']} | "
                f"{r['theoretical_max_sagitta_m']*1000:.4f} | {r['mae_m']*1000:.6f} | "
                f"{r['rmse_m']*1000:.6f} | {r['max_error_m']*1000:.6f} | {r['sign_match_pct']:.4f} |"
            )
        lines.append("")

    matrix_p = base_dir / "matrix.json"
    if matrix_p.exists():
        rows = load_json(matrix_p)
        lines.append("## 2. Static SDF Matrix — GL_R32F (JFA+1 & ExactBaseline)\n")
        lines.append("Sign measures agreement with the reference. It does not apply to unsigned fields.\n")
        lines.append("| Model | Res | Δx (mm) | Method | Mode | Total (ms) | Seed | Flood | Fin | Speedup | Static MiB | Active tmp MiB | Alloc tmp MiB | MAE (mm) | MAE (Δx) | RMSE (Δx) | Max (Δx) | Sign (%) |")
        lines.append("| :--- | ---: | ---: | :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
        for r in rows:
            if r["format"] != "GL_R32F":
                continue
            if r["method"] != "ExactBaseline" and r["variant"] != "JFA+1":
                continue
            t = r["timing"]
            v = r["vram"]
            e = r["error_vs_ref"]
            sp = f"{r['speedup_vs_exact']:.2f}×" if r["speedup_vs_exact"] is not None else "—"
            if e is None:
                mae_mm = mae_v = rmse_v = max_v = sign_s = "—"
            else:
                mae_mm = f"{e['mae_m']*1000:.4f}"
                mae_v = f"{e['mae_voxels']:.4f}"
                rmse_v = f"{e['rmse_voxels']:.4f}"
                max_v = f"{e['max_error_voxels']:.4f}"
                sign_s = sign_agreement(r, e, 3)
            mode = r.get("exact_dispatch_mode", "")
            lines.append(
                f"| {r['model']} | {r['resolution']}³ | {r['voxel_size_m']*1000:.2f} | {r['method']} | {mode} | "
                f"{t['total']['median_ms']:.3f} | {t['seed']['median_ms']:.3f} | {t['flood']['median_ms']:.3f} | "
                f"{t['finalize']['median_ms']:.3f} | {sp} | {v['output_tex_mib']:.2f} | "
                f"{v['active_temp_vram_mib']:.2f} | {v['reported_temp_vram_mib']:.2f} | "
                f"{mae_mm} | {mae_v} | {rmse_v} | {max_v} | {sign_s} |"
            )
        lines.append("")

        lines.append("## 2b. JFA Variant Comparison at 128³ (GL_R32F)\n")
        lines.append("| Model | Method | Variant | Total (ms) | Flood (ms) | MAE (mm) | MAE (Δx) | RMSE (Δx) | P99 (Δx) | Max (Δx) | Sign (%) |")
        lines.append("| :--- | :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
        for r in rows:
            if r["resolution"] == 128 and r["format"] == "GL_R32F" and r["method"] != "ExactBaseline":
                e = r["error_vs_ref"]
                if not e:
                    continue
                lines.append(
                    f"| {r['model']} | {r['method']} | {r['variant']} | "
                    f"{r['timing']['total']['median_ms']:.3f} | {r['timing']['flood']['median_ms']:.3f} | "
                    f"{e['mae_m']*1000:.4f} | {e['mae_voxels']:.5f} | {e['rmse_voxels']:.5f} | "
                    f"{e['p99_error_voxels']:.5f} | {e['max_error_voxels']:.4f} | {sign_agreement(r, e)} |"
                )
        lines.append("")

        lines.append("## 2c. Pure GL_R16F Quantization Error (GL_R16F vs same-method GL_R32F at 128³)\n")
        lines.append("| Model | Method | Variant | Out MiB (R16F vs R32F) | Quant MAE (mm) | Quant Max (mm) | Quant MAE (Δx) | Quant Sign (%) |")
        lines.append("| :--- | :--- | :--- | :--- | ---: | ---: | ---: | ---: |")
        for r in rows:
            if r["resolution"] == 128 and r["format"] == "GL_R16F" and r["quant_vs_r32f"] is not None:
                if r["method"] != "ExactBaseline" and r["variant"] != "JFA+1":
                    continue
                q = r["quant_vs_r32f"]
                lines.append(
                    f"| {r['model']} | {r['method']} | {r['variant']} | "
                    f"{r['vram']['output_tex_mib']:.1f} vs {r['vram']['output_tex_mib']*2:.1f} | "
                    f"{q['mae_m']*1000:.5f} | {q['max_error_m']*1000:.4f} | "
                    f"{q['mae_voxels']:.6f} | {sign_agreement(r, q)} |"
                )
        lines.append("")

    scaling_p = base_dir / "scaling.json"
    if scaling_p.exists():
        lines.append("## 3. Triangle-Count Scaling at 128³ (GL_R32F, JFA+1)\n")
        lines.append("| Label | Tris | Unsigned | Exact (ms) | Mode | Shell total | Shell seed | Shell flood | Shell fin | GBuf total | GBuf flood |")
        lines.append("| :--- | ---: | :---: | ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: |")
        for r in load_json(scaling_p):
            ex = f"{r['exact_total_ms']:.3f}" if r["exact_total_ms"] is not None else "skip"
            lines.append(
                f"| {r['label']} | {r['triangles']} | {r['unsigned']} | {ex} | {r['exact_mode']} | "
                f"{r['shell_total_ms']:.3f} | {r['shell_seed_ms']:.3f} | {r['shell_flood_ms']:.3f} | "
                f"{r['shell_finalize_ms']:.3f} | {r['gbuf_total_ms']:.3f} | {r['gbuf_flood_ms']:.3f} |"
            )
        lines.append("")

    cam_p = base_dir / "camera.json"
    if cam_p.exists():
        lines.append("## 4. Multi-View Camera G-Buffer Accumulation (Suzanne, W = 2 m)\n")
        lines.append("| Res | Sign mode | Views | Added view | GPU (ms) | MAE (mm) | MAE (Δx) | Band MAE (mm) | Sign (%) |")
        lines.append("| ---: | :--- | ---: | :--- | ---: | ---: | ---: | ---: | ---: |")
        for r in load_json(cam_p):
            if r["view_count"] in (1, 2, 3, 4, 6, 8, 12):
                lines.append(
                    f"| {r['resolution']}³ | {r['sign_mode']} | {r['view_count']} | {r['added_view']} | "
                    f"{r['total_ms']:.3f} | {r['mae_m']*1000:.3f} | {r['mae_voxels']:.4f} | "
                    f"{r['band_2vx_mae_m']*1000:.3f} | {r['sign_match_pct']:.3f} |"
                )
        lines.append("")

    dyn_p = base_dir / "dynamic.json"
    if dyn_p.exists():
        lines.append("## 5. Dynamic Local SDF in Sponza (Scene 6, W = 3 m, 960×540)\n")
        lines.append("| Mode | Res | Format | Δx (mm) | Clear | Splat | Resolve | Flood | Fin | Build (ms) | Trace (ms) | Render (ms) | Total GPU (ms) | Output MiB | Active tmp MiB |")
        lines.append("| :--- | ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
        for r in load_json(dyn_p):
            # Older runs assumed a format when they calculated the output size.
            output_mib = f"{r['output_vram_mib']:.3f}" if "format" in r else "N/A"
            lines.append(
                f"| {r['mode']} | {r['dynamic_resolution']}³ | {r.get('format', 'N/A')} | {r['voxel_size_mm']:.1f} | "
                f"{r['clear_median_ms']:.3f} | {r['splat_median_ms']:.3f} | {r['resolve_median_ms']:.3f} | "
                f"{r['flood_median_ms']:.3f} | {r['finalize_median_ms']:.3f} | {r['dynamic_build_median_ms']:.3f} | "
                f"{r['path_trace_median_ms']:.3f} | {r['render_median_ms']:.3f} | {r['total_frame_gpu_ms']:.3f} | "
                f"{output_mib} | {r['active_temp_vram_mib']:.2f} |"
            )
        lines.append("")

    viewer_p = base_dir / "viewer.json"
    if viewer_p.exists():
        lines.append("## 6. Interactive Viewer Timings (960×540, 1 SPP + SVGF)\n")
        lines.append("| Scene | Label | Method | Res | Textured | Trace (ms) | Render (ms) | Dyn SDF (ms) | Total (ms) | Equiv FPS |")
        lines.append("| :--- | :--- | :--- | ---: | :---: | ---: | ---: | ---: | ---: | ---: |")
        for r in load_json(viewer_p):
            lines.append(
                f"| S{r['scene_index']} {r['scene_name']} | {r['label']} | {r['method']} | "
                f"{r['resolution']} | {r['textured_meshes']} | {r['path_trace_median_ms']:.3f} | "
                f"{r['render_median_ms']:.3f} | {r['dynamic_build_median_ms']:.3f} | "
                f"{r['total_gpu_ms']:.3f} | {r['equiv_gpu_fps']:.1f} |"
            )
        lines.append("")

    light_p = base_dir / "lighting.json"
    if light_p.exists():
        lighting = load_json(light_p)
        lines.append("## 7. Lighting comparison (480×270, paired raw samples)\n")
        lines.append("Sponza uses the 256³ R32F shell as its reference. The other scenes use ExactBaseline.\n")
        scale = lighting_step_scale(lighting)
        if scale is not None:
            lines.append(f"The volume step scale is {scale:.2f} for all methods.\n")
        lines.append("| Scene | Res | Method | Variant | Format | Ref noise | RMSE (same) | PSNR1 (same) | SSIM (same) | RMSE (hi-res) | SSIM (hi-res) |")
        lines.append("| :--- | ---: | :--- | :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: |")
        for r in lighting:
            rs = f"{r['rmse_vs_same_res_exact']:.5f}" if r["rmse_vs_same_res_exact"] is not None else "—"
            ps = f"{r['psnr1_vs_same_res_db']:.2f}" if r["psnr1_vs_same_res_db"] is not None else ("∞" if r["rmse_vs_same_res_exact"] == 0 else "—")
            ss = f"{r['ssim_vs_same_res']:.4f}" if r["ssim_vs_same_res"] is not None else "—"
            lines.append(
                f"| {r['scene']} | {r['resolution']}³ | {r['method']} | {r['variant']} | {r['format']} | "
                f"{r['same_res_ref_noise_rmse']:.5f} | {rs} | {ps} | {ss} | "
                f"{r['rmse_vs_hi_res_exact']:.5f} | {r['ssim_vs_hi_res']:.4f} |"
            )
        lines.append("")

    out_path.write_text("\n".join(lines), encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate tables and plots from tfm_sdf_benchmark output.")
    parser.add_argument("input_dir", type=Path, help="Benchmark output directory containing manifest.json")
    parser.add_argument("--figures-dir", type=Path, default=None, help="Output folder for PNG figures")
    parser.add_argument("--lang", choices=("en", "es"), default="en", help="Language for figure labels")
    args = parser.parse_args()

    base = args.input_dir
    fig_dir = args.figures_dir or (base / "figures")
    fig_dir.mkdir(parents=True, exist_ok=True)
    setup_style()

    if (base / "scaling.json").exists():
        plot_scaling_triangles(load_json(base / "scaling.json"), fig_dir, args.lang)
    if (base / "matrix.json").exists():
        matrix = load_json(base / "matrix.json")
        plot_resolution_stages(matrix, fig_dir, args.lang)
        plot_error_and_variants(matrix, fig_dir, args.lang)
        plot_vram_breakdown(matrix, fig_dir, args.lang)
    if (base / "camera.json").exists():
        plot_camera_accumulation(load_json(base / "camera.json"), fig_dir, args.lang)
    if (base / "dynamic.json").exists():
        plot_dynamic_sponza(load_json(base / "dynamic.json"), fig_dir, args.lang)
    viewer = load_json(base / "viewer.json") if (base / "viewer.json").exists() else []
    lighting = load_json(base / "lighting.json") if (base / "lighting.json").exists() else []
    if viewer or lighting:
        plot_viewer_and_lighting(viewer, lighting, fig_dir, args.lang)
    if (base / "slices").exists():
        plot_slices(base / "slices", fig_dir, args.lang)
    if (base / "images").exists():
        plot_lighting_grid(base / "images", fig_dir, args.lang)

    report_path = base / "report_summary.md"
    write_markdown_report(base, report_path)
    print(f"Generated figures in {fig_dir} and summary in {report_path}")


if __name__ == "__main__":
    main()
