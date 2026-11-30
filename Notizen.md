# Feststellungen im Bezug auf die Aufgabenstellung twmailer_pro.pdf #
## LOGIN ##
### Blockieren nach 3 Fehlversuchen ###



- For security reasons only 3 login attempts are allowed per user and IP.
- In case the user fails to login within 3 attempts her/his IP is blacklisted for 1 minute.


    Die Aufgabenstellung ist bei „per user and IP“ nicht ganz eindeutig. Für unser Projekt verstehen wir „user“ als Client. Deshalb zählen wir fehlgeschlagene Logins pro Client-IP – unabhängig davon, welchen Benutzernamen der Client eingibt oder ob er sich neu verbindet. Nach dem dritten Fehlversuch sperren wir die IP-Adresse für eine Minute. Der Benutzername selbst wird nicht gesperrt.
<br/><br/>
- Persist the blacklist

    Die Sperrliste wird in einer Datei gespeichert, damit eine noch aktive Sperre auch nach einem Serverneustart erhalten bleibt. Wir speichern dabei auch, wann die Sperre abläuft. Abgelaufene Sperren werden beim Start nicht übernommen.

    Fehlversuche, die noch nicht zu einer Sperre geführt haben, speichern wir nicht. Sie bleiben im Arbeitsspeicher, werden nach einem erfolgreichen Login gelöscht und gehen bei einem Serverneustart verloren. Einen zusätzlichen Timeout für diese Zähler gibt es nicht. (Da in der Aufgabenstellung nicht anderst verlangt, wurde dies als ausreichend für das Projekt bewertet. In einem größeren Projekt, wo ein Server länger läuft sollte ein Timeout für solche Zähler existieren, da die Liste der Versuche potentiell sehr lang werden könnte)

    Da der Server mehrere Threads verwendet, greifen diese gemeinsam auf die Zähler und die Sperrliste zu. Gleichzeitige Änderungen müssen deshalb geschützt werden.
