# Model metadata

CAI uses provider catalogs and configured metadata for model choices,
reasoning levels, service tiers, context limits and pricing. Providers
supply different fields. `--model-metadata FILE` selects an application
metadata file. C hosts can supply metadata in the client configuration.
Use `/model`, `/reasoning` and `/tier list` for the current choices.

## Codex compatibility baseline maintenance

ChatGPT catalog discovery advertises a supported Codex compatibility version
chosen by the adapter. It is independent of CAI's release version.
Changes to that baseline should be verified against catalog discovery and
model selection. See the model catalog implementation and `cai/models.h`.

## Maintaining metadata

Keep model IDs and provider capability or pricing data traceable to their
sources. An advertised difference across accounts or endpoints belongs to
the provider catalog. Update fallback data and its checks together when the
provider does not supply a field. [Providers](providers.md) · [Development](development.md)
