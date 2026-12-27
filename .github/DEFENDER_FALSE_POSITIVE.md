# Defender false-positive playbook

## Scope

Use this when any release binary is flagged by Microsoft Defender or SmartScreen.

## Prerequisites

- Release built from a clean tagged commit.
- Release signed with Azure Artifact Signing and a Public Trust certificate profile.
- Published release artifacts include `SHA256SUMS.txt`.

## Release signing setup

1. In Azure, create a Public Trust certificate profile for the verified publisher.
2. Create a Microsoft Entra workload identity and grant it the Artifact Signing Certificate Profile Signer role for the signing profile. Add a federated credential with issuer `https://token.actions.githubusercontent.com`, audience `api://AzureADTokenExchange`, and subject `repo:MythicFoundry/scratchpad:environment:release-signing`.
3. In MythicFoundry/scratchpad, create the GitHub environment `release-signing`. Restrict deployments to release tags matching `v*` and the trusted branch used for manual previews. Require reviewer approval if available.
4. Set Actions variables `AZURE_CLIENT_ID`, `AZURE_TENANT_ID`, `AZURE_SUBSCRIPTION_ID`, `AZURE_SIGNING_ENDPOINT`, `AZURE_SIGNING_ACCOUNT`, and `AZURE_SIGNING_PROFILE`. Use the release environment or organization variables scoped to Scratchpad.
5. Run **Build and Release** manually from the allowed branch. Download the `signed-release-preview` artifact. Check the SHA-256 sums and verify the publisher and timestamp on each installer and the executable from each ZIP. Install each architecture on a compatible Windows machine and verify the installed executable before tagging.

[Azure Artifact Signing OIDC setup](https://github.com/Azure/artifact-signing-action/blob/main/docs/OIDC.md)


## Fast triage

1. Download flagged file from the release page.
2. Verify SHA-256 matches the release `SHA256SUMS.txt`.
3. Verify digital signature is present and valid.
4. Confirm detection name and engine version from Defender history.

## Microsoft submission

1. Submit file to Microsoft Security Intelligence portal:
   - https://www.microsoft.com/en-us/wdsi/filesubmission
2. Choose software developer submission type.
3. Include these details:
   - Product: Scratchpad
   - Version/tag
   - Architecture (x86/x64/ARM64)
   - SHA-256
   - Direct release URL
   - Detection name shown by Defender
4. Request malware classification review and false-positive removal.

## Follow-up checklist

- Track Microsoft submission ID in issue #26.
- Re-scan after Microsoft response.
- If cleared, post confirmation and close issue.
- If still flagged, submit again with latest signed build and updated hashes.
