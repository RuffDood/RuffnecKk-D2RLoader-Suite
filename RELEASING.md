# Release a plugin on the D2RLoader Hub

Publishing a GitHub release uploads its ZIP to the plugin's Hub page. The Hub
scans the file and can hold it for a moderator.

## Set up once

1. Get an API token from the D2RLoader website.
2. In this repository, open **Settings > Secrets and variables > Actions** and
   add it as the repository secret `D2RLOADER_TOKEN`. Never commit it.

## Release a version

1. Make `RuffnecKk-<plugin>-v<version>.zip` from the DLL that you tested:
   the DLL in `plugins/`, its settings file in `config/`.
2. Check it on your computer:

   ```powershell
   py scripts/check_hub_release.py --tag remote-stash-v3.0.0 --package <zip> --changelog <notes.md>
   ```

3. Create a GitHub release with that ZIP attached. Its tag is
   `<hub-name>-v<version>`. `<hub-name>` is the last part of the plugin's Hub
   address, which can differ from its folder here: `mass-id`, not
   `mass-identify`.
4. Write the changelog in the release notes. Untick **Set as the latest release**.
5. Publish it. This starts the upload. Then check the version on the Hub page.

Drafts, pre-releases and Suite tags such as `v1.4.2` are not uploaded.

## If the upload fails

Fix the cause, then run **Actions > Upload a plugin to the D2RLoader Hub** with
the release's tag. Leave **upload** off to only run the checks. Look at the Hub
page first: if the version is there, do not upload it again.

## Do on the Hub yourself

A new plugin's first page, its description, images and supported D2RLoader
version. This workflow only adds a version to an existing page.
