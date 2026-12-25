# Documentation maintenance

The Markdown under `wiki/` is the versioned source of the GitHub Wiki. Keep the root README focused on entry points and use the Wiki for setup, workflows and reference material. Use relative links between versioned pages. Keep the detailed EKF derivation with the estimator project. [GitHub Wiki source](Home.md) · [Lean EKF math](../firmware_mt07_telmod/lean_ekf.md)

## Doxygen and API documentation

Run this from any one of the four ESP-IDF projects (`hwtest_mt07_telmod`, `gvret_mt07_telmod`, `bletest_mt07_telmod`, `firmware_mt07_telmod`).

```sh
doxygen Doxyfile
```

Open `doc/html/index.html` in that project. The Doxygen Awesome assets are under `doxygen-theme/`, and generated output in `doc/` is ignored. The telemetry firmware's Markdown filter requires Python and its HTML uses MathJax for equations. [Telemetry Doxyfile](../firmware_mt07_telmod/Doxyfile) · [Markdown filter](../tools_mt07_telmod/maintenance/doxygen_math.py)

## Export the GitHub Wiki

From the repository root, export to a folder outside `wiki/` to review the resulting Markdown.

```sh
python tools_mt07_telmod/maintenance/export_wiki.py firmware_mt07_telmod/build-sim/wiki-export
```

The exporter rewrites links between Wiki pages to their GitHub Wiki URLs. It rewrites links to source paths as GitHub repository links on `main` and includes `_Sidebar.md`. A missing relative target fails the export. [Exporter](../tools_mt07_telmod/maintenance/export_wiki.py)

## Publish the GitHub Wiki

The native Wiki has a separate Git repository. Once the main repository's changes are on `main`, export to a local Wiki clone from the repository root.

```sh
git clone https://github.com/alth0/mt07-esp32s3-telmod.wiki.git ../mt07-esp32s3-telmod.wiki
python tools_mt07_telmod/maintenance/export_wiki.py ../mt07-esp32s3-telmod.wiki
git -C ../mt07-esp32s3-telmod.wiki status --short
```

Review the changes, then commit and push them through the Wiki clone. Export updates the pages present in the source directory. Handle a removed or renamed page explicitly so existing URLs lead somewhere useful. Keep the existing slugs when another guide or an external link relies on them. [GitHub Wiki editing guide](https://docs.github.com/en/communities/documenting-your-project-with-wikis/adding-or-editing-wiki-pages)
