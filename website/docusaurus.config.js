/**
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

const fs = require('fs');
const path = require('path');
const {themes} = require('prism-react-renderer');

// The docs live beside the library, where a test keeps their code and diagrams
// true to it: di/docs on GitHub, two levels up in Meta's monorepo.
const DOCS_CANDIDATES = ['../di/docs', '../../docs'].map(dir =>
  path.resolve(__dirname, dir),
);
const DOCS = DOCS_CANDIDATES.find(dir =>
  fs.existsSync(path.join(dir, 'README.md')),
);
if (DOCS === undefined) {
  throw new Error(`No docs directory at ${DOCS_CANDIDATES.join(' or ')}`);
}

/** @type {import('@docusaurus/types').Config} */
module.exports = {
  title: 'facebook::di',
  tagline:
    "Your service's object graph, checked by the compiler, started concurrently, torn down safely",
  url: 'https://meta.github.io',
  baseUrl: '/di/',
  organizationName: 'meta',
  projectName: 'di',
  trailingSlash: true,
  onBrokenLinks: 'throw',
  // CommonMark for .md files: the C++ prose is full of <T> and {}, which MDX
  // would parse as JSX.
  markdown: {
    format: 'detect',
    mermaid: true,
    hooks: {
      onBrokenMarkdownLinks: 'throw',
    },
  },
  themes: ['@docusaurus/theme-mermaid'],

  presets: [
    [
      'classic',
      /** @type {import('@docusaurus/preset-classic').Options} */
      ({
        docs: {
          path: DOCS,
          routeBasePath: '/',
          sidebarPath: require.resolve('./sidebars.js'),
          // docPath is relative to DOCS; a string editUrl would join the path
          // relative to this directory instead.
          editUrl: ({docPath}) =>
            `https://github.com/meta/di/edit/main/di/docs/${docPath}`,
        },
        blog: false,
        theme: {
          customCss: require.resolve('./src/css/custom.css'),
        },
      }),
    ],
  ],

  themeConfig:
    /** @type {import('@docusaurus/preset-classic').ThemeConfig} */
    ({
      navbar: {
        title: 'facebook::di',
        items: [
          {
            type: 'docSidebar',
            sidebarId: 'docs',
            position: 'left',
            label: 'Docs',
          },
          {
            href: 'https://github.com/meta/di',
            label: 'GitHub',
            position: 'right',
          },
        ],
      },
      footer: {
        style: 'dark',
        links: [
          {
            title: 'Legal',
            // Meta's open-source sites must link these.
            items: [
              {label: 'Privacy', href: 'https://opensource.fb.com/legal/privacy/'},
              {label: 'Terms', href: 'https://opensource.fb.com/legal/terms/'},
              {label: 'Cookies', href: 'https://opensource.fb.com/legal/cookie-policy/'},
            ],
          },
        ],
        copyright: `Copyright © ${new Date().getFullYear()} Meta Platforms, Inc. Built with Docusaurus.`,
      },
      prism: {
        theme: themes.github,
        darkTheme: themes.dracula,
        additionalLanguages: ['cpp', 'cmake'],
      },
    }),
};
