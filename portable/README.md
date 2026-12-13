# Lanceur portable 2.4

Modifications du 13 décembre 2026 par papoulou à partir de la révision fc80b01 de bymodify-ux. Le lanceur Avalonia remplace ici l’interface de lancement d’origine. Les sauvegardes restent compatibles avec la version portable 2.2 et 2.3.

## Recompiler l’interface

Sous Windows x64 avec Python 3 et le SDK .NET 10, depuis la racine du dépôt, place le [binaire publié](https://github.com/papoulou/Dying-Light-VR/releases/download/portable-v2.4/Dying-Light-VR-Portable-V2.4.exe) dans Téléchargements puis exécute dans PowerShell :

```powershell
python portable/prepare.py "$HOME\Downloads\Dying-Light-VR-Portable-V2.4.exe"
dotnet publish portable/Avalonia/Portable.csproj -c Release -r win-x64 --self-contained true -o b/publish
```

Le script vérifie les empreintes du fichier et de l’archive intégrée avant de la réutiliser, sans exécuter le lanceur. Cette étape reprend les dépendances et ressources de la version publiée, dont la liste figure dans [manifest.sha256](manifest.sha256). Elle ne recompile pas les DLL natives.

## Sources natives

Les changements concernent `src/bootstrap` (DXVK privé, NGX, FXAA), `src/ovr2xr` (suivi, miroir et partage des images) et `src/dxvk` (couche Vulkan). Voir les [prérequis du projet original](../README-upstream.md). Ajouter les en-têtes du SDK Vulkan dans VULKAN_SDK/Include. Les cibles CMake sont xinput1_3, LibOVRRT64_1 et dlvr_lab. Utiliser DLVR_BETA_BUILD=ON et DLVR_GAME_DIR=OFF pour éviter le déploiement automatique. Les SDK externes ne sont pas inclus dans le dépôt. Le projet natif réorganisé pour ce fork doit encore être validé par une compilation complète.

Le mode `--preview` produit un aperçu local. Il peut afficher le chemin du jeu. Vérifier ce chemin avant de partager une capture.

## Rendu de la V2.4

Le mode natif utilise le marqueur `dlvr/aa_native.txt` avec la valeur `smaa2`. Le moteur effectue deux passes spatiales par œil. Le fichier `DW/Data3.pak` fourni contient cette variante dans `render_loop.ppfx` et `dlvr_nobloom.ppfx`. Le lanceur vérifie le pack intégré avant le déploiement. L’empreinte publique de chaque ressource est dans `manifest.sha256`. La liste interne `@release` est héritée du pack de base et ne sert pas au contrôle de la V2.4.

Le profil par défaut utilise le pont OpenXR stable. La lecture de la configuration de NeuralRenderingVR est facultative. Ce logiciel n’est pas requis.
