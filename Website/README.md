# MetaHuman landing page

This static explainer is deployed as the Cloudflare Pages project `metahuman` at
`metahuman.pages.dev`, with `metahuman.ci.computer` attached as a custom domain. Its proxied CNAME
now points to the Pages project; allow Cloudflare to finish certificate validation before relying
on the custom hostname. The explainer is separate from the private Pixel Streaming endpoint: only
the explainer is public. The main action opens the public CI Portal login. Access still requires the CI tailnet.
The developer action links to the public GitHub repository. The private streaming hostname stays
in deployment configuration. When editing styles, set the stylesheet query in index.html to the
first 16 hexadecimal digits of the SHA-256 of styles.css.

## Preview

```sh
npx wrangler pages dev .
```

## Deploy

From this directory, after reviewing the static page changes:

```sh
npx wrangler pages deploy . --project-name metahuman
```

Custom-domain setup is managed in Cloudflare Pages → `metahuman` → Custom domains.
