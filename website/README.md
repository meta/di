# facebook::di website

The [Docusaurus](https://docusaurus.io/) site for `facebook::di`, published to
GitHub Pages by `.github/workflows/website.yml`. Its pages are the docs
in `di/docs`; this directory holds only the site's configuration.

It uses Yarn 1 (classic), which `yarn.lock` is written for.

    yarn install --frozen-lockfile
    yarn start   # a local preview with live reload
    yarn build   # the static site, in build/; fails on a broken link
