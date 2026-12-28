# Steps to get free signing (SignPath Foundation)

1. Create a GitHub account (turn on two-factor authentication) and a new PUBLIC repository,
   e.g. `jonbunch/data-backup`. Upload everything in this folder.
2. Publish a first release (unsigned): on GitHub > Actions > "release" > Run workflow, or push a tag:
   `git tag v1.1.1 && git push --tags`. SignPath wants at least one earlier release.
3. Apply at https://signpath.org (Apply). Give the repo URL, say it is a Windows backup utility for
   repair technicians, MIT licensed, and link the README "Code signing policy" section.
4. After approval, SignPath gives you an organization id and a project. In their web UI:
   - create the signing policy `release-signing`;
   - create two artifact configurations, slugs `program` and `installer`, pasting the XML from
     `.signpath/artifact-configuration-*.xml`;
   - connect the GitHub trusted build system and make an API token.
5. In GitHub > Settings > Secrets and variables > Actions:
   - secret `SIGNPATH_API_TOKEN`
   - variables `SIGNPATH_ORGANIZATION_ID`, `SIGNPATH_PROJECT_SLUG`, and `SIGNPATH_ENABLED` = `true`
6. Push a new tag (e.g. `v1.1.2`). The release will contain signed files.

Names and options can change on SignPath's side; follow their onboarding pages where they differ.
