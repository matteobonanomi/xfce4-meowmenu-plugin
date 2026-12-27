---
layout: default
title: Translations
nav_order: 8
---

# Translation status

MeowMenu checks each catalog with gettext. Missing translations fall back
to English. Review records who checked the wording for that exact locale.

- **Not reviewed** means no human review has been recorded.
- **Users** means native speakers who use MeowMenu checked the translation.
- **Maintainer** means I reviewed the wording during development.

Later edits can change coverage. Review labels persist until the maintainer
updates them explicitly and apply only to the listed locale.

To improve a language, edit `po/<locale>.po`, run
`msgfmt --check --check-format -o /dev/null po/<locale>.po`, and
[open a pull request](https://github.com/matteobonanomi/xfce4-meowmenu-plugin/pulls).

<!-- BEGIN GENERATED TRANSLATION STATUS -->

The current inventory of 279 message identities is the denominator.
Accepted counts complete, non-fuzzy localized wording and source wording kept with exactly one locale-specific `Source-equivalent:` comment. Equal source wording without that decision stays review-needed. Fuzzy values are review-needed; empty or partial values and absent identities earn no credit. Retired catalog entries are excluded. Coverage is accepted divided by the current inventory, rounded to the nearest whole percent with exact halves upward. Empty or missing values display the source English fallback. Technical validity and accepted coverage do not establish fluent review.

Coverage shows the percentage of current interface messages with an accepted translation. Even 100% coverage can include mistakes. Review tells you who has checked the wording.

| Locale | Coverage | Review |
|---|---:|---|
| `am` | 73% | Not reviewed |
| `ar` | 100% | Not reviewed |
| `ast` | 96% | Not reviewed |
| `be` | 99% | Not reviewed |
| `bg` | 100% | Not reviewed |
| `ca` | 100% | Not reviewed |
| `ca@valencia` | 100% | Not reviewed |
| `cs` | 100% | Not reviewed |
| `cy` | 94% | Not reviewed |
| `da` | 100% | Not reviewed |
| `de` | 100% | Users |
| `el` | 100% | Not reviewed |
| `en_GB` | 100% | Maintainer |
| `eo` | 100% | Not reviewed |
| `es` | 100% | Users |
| `et` | 100% | Not reviewed |
| `eu` | 98% | Not reviewed |
| `fa` | 100% | Not reviewed |
| `fi` | 100% | Not reviewed |
| `fr` | 100% | Users |
| `gl` | 100% | Not reviewed |
| `he` | 100% | Not reviewed |
| `hr` | 100% | Not reviewed |
| `hu` | 100% | Not reviewed |
| `id` | 100% | Not reviewed |
| `ie` | 89% | Not reviewed |
| `is` | 100% | Not reviewed |
| `it` | 100% | Maintainer |
| `ja` | 100% | Not reviewed |
| `ka` | 97% | Not reviewed |
| `kk` | 100% | Not reviewed |
| `ko` | 100% | Not reviewed |
| `lt` | 100% | Not reviewed |
| `lv` | 100% | Not reviewed |
| `ms` | 100% | Not reviewed |
| `nb` | 100% | Not reviewed |
| `ne` | 100% | Not reviewed |
| `nl` | 100% | Not reviewed |
| `oc` | 99% | Not reviewed |
| `pl` | 100% | Not reviewed |
| `pt` | 100% | Not reviewed |
| `pt_BR` | 99% | Not reviewed |
| `ro` | 99% | Not reviewed |
| `ru` | 100% | Not reviewed |
| `sk` | 100% | Not reviewed |
| `sl` | 100% | Not reviewed |
| `sr` | 100% | Not reviewed |
| `sr@latin` | 97% | Not reviewed |
| `sv` | 99% | Not reviewed |
| `th` | 100% | Not reviewed |
| `tr` | 100% | Not reviewed |
| `uk` | 100% | Not reviewed |
| `uz` | 99% | Not reviewed |
| `vi` | 100% | Not reviewed |
| `zh_CN` | 100% | Not reviewed |
| `zh_TW` | 100% | Not reviewed |

<!-- END GENERATED TRANSLATION STATUS -->
