# Documentation maintenance

The Markdown pages under `wiki/` are the source for the project guides.
Each project README points to its guide and identifies the application.
Keep user workflows and protocol references here. Keep code-level notes
with the C sources and the estimator derivation in
[lean_ekf.md](../firmware_mt07_telmod/lean_ekf.md).

## Doxygen and API documentation

Each ESP-IDF project contains its own `Doxyfile` and the Doxygen Awesome
theme. Run this from `hwtest_mt07_telmod`, `gvret_mt07_telmod`,
`bletest_mt07_telmod`, or `firmware_mt07_telmod`.

```sh
doxygen Doxyfile
```

Open `doc/html/index.html` in that project. The generated output is ignored
by Git. The telemetry firmware's Markdown filter also needs Python, and
its generated HTML loads MathJax for the EKF equations.

## Publish the GitHub Wiki

The [GitHub Wiki](https://github.com/alth0/mt07-esp32s3-telmod/wiki)
has its own Git repository. For a new Wiki, GitHub makes this
repository available after the first page is saved in the web UI.
[GitHub's Wiki steps](https://docs.github.com/en/communities/documenting-your-project-with-wikis/adding-or-editing-wiki-pages)

Run the following from the main repository root.

```sh
git clone https://github.com/alth0/mt07-esp32s3-telmod.wiki.git ../mt07-esp32s3-telmod.wiki
python firmware_mt07_telmod/tools/export_wiki.py ../mt07-esp32s3-telmod.wiki
git -C ../mt07-esp32s3-telmod.wiki status --short
```

Review the changed pages, then commit and push them to the Wiki's default
branch. The exporter rewrites links to work in the native Wiki and
includes the custom sidebar. It only writes the pages in `wiki/`.
Publish the documentation changes to the main repository as well so
the native Wiki's source links resolve against `main`.
